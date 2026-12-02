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
    return fopen(p, mode);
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
    d->h = FindFirstFileA(d->pat, &d->fd);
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
    if (!d->first && !FindNextFileA(d->h, &d->fd))
        return NULL;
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
    if (!GetFileAttributesExA(p, GetFileExInfoStandard, &a))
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

double atof(const char *s)
{
    return strtod(s, NULL);
}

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
