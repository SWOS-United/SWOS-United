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
#include <direct.h>
#include <stdlib.h>
#include <string.h>
#include "ogxbox/dirent.h"
#include "ogxbox/sys/stat.h"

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
    const LONGLONG t0 = io_now();
    FILE *f = fopen(p, mode);
    io_add(IO_FOPEN, t0);
    return f;
}

FILE *ogx_freopen(const char *path, const char *mode, FILE *f)
{
    char p[MAX_PATH];
    if (!path)
        return freopen(NULL, mode, f);
    ogx_path_into(p, sizeof p, path);
    return freopen(p, mode, f);
}

/* rename() over an existing file fails on FATX as on Windows; the game's
 * save-by-temp-file pattern expects POSIX replace. */
int ogx_rename(const char *from, const char *to)
{
    char a[MAX_PATH], b[MAX_PATH];
    ogx_path_into(a, sizeof a, from);
    ogx_path_into(b, sizeof b, to);
    if (rename(a, b) == 0)
        return 0;
    remove(b);
    return rename(a, b);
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

int ogx_mkdir(const char *path, ...)
{
    char p[MAX_PATH];
    ogx_path_into(p, sizeof p, path);
    return _mkdir(p);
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

/* One process, no environment: the test harness's switches have nothing to set. */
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
int Ogx_SetVideoMode(void)
{
    return XVideoSetMode(640, 480, 32, REFRESH_DEFAULT) ? 1 : 0;
}

#endif /* SWOS_OGXBOX_BUILD */
