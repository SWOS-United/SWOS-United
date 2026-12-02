/*
 * platform_ogxbox.c - the POSIX bits nxdk lacks, for the original Xbox build
 * (Makefile.ogxbox, branch ogxbox, experimental): opendir/readdir/closedir and
 * stat/mkdir on the Win32-style API nxdk provides. Declared in include/ogxbox/.
 * Compiles to nothing on every other target.
 */
#ifdef SWOS_OGXBOX_BUILD

#undef WriteFile             /* (swos_platform.h renames the game's) */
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

/* "a/b/" -> "a\b": nxdk's object manager paths want backslashes. */
static size_t ogx_path(char *out, size_t cap, const char *in)
{
    size_t n = 0;
    for (; in[n] && n + 1 < cap; n++)
        out[n] = in[n] == '/' ? '\\' : in[n];
    while (n > 3 && out[n - 1] == '\\')
        n--;
    out[n] = 0;
    return n;
}

DIR *opendir(const char *path)
{
    DIR *d = (DIR *)calloc(1, sizeof *d);
    if (!d)
        return NULL;
    size_t n = ogx_path(d->pat, sizeof d->pat - 3, path);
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
    ogx_path(p, sizeof p, path);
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
    ogx_path(p, sizeof p, path);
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
    *f = fopen(name, mode);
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

#endif /* SWOS_OGXBOX_BUILD */
