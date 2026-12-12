/* sys/stat.h for the original Xbox: nxdk declares no stat(). Makefile.ogxbox
 * only; implemented in src/platform_ogxbox.c (GetFileAttributesExA, _mkdir). */
#ifndef OGXBOX_SYS_STAT_H
#define OGXBOX_SYS_STAT_H

#include <stdint.h>
#include <time.h>

#define S_IFMT   0170000
#define S_IFDIR  0040000
#define S_IFREG  0100000
#define S_ISDIR(m) (((m) & S_IFMT) == S_IFDIR)
#define S_ISREG(m) (((m) & S_IFMT) == S_IFREG)
#define S_IRUSR 0400
#define S_IWUSR 0200
#define S_IXUSR 0100
#define S_IRWXU 0700
#define S_IRWXG 0070
#define S_IRWXO 0007
#define _S_IFDIR S_IFDIR
#define _S_IFREG S_IFREG

struct stat {
    uint32_t st_mode;
    uint64_t st_size;
    time_t   st_mtime;
};

#ifdef __cplusplus
extern "C" {
#endif
int ogx_stat(const char *path, struct stat *st);
int ogx_mkdir(const char *path, ...);
int ogx_rmdir(const char *path);
#ifdef __cplusplus
}
#endif
#define stat(p, s) ogx_stat((p), (s))
#define lstat(p, s) ogx_stat((p), (s))
#define mkdir ogx_mkdir
#define rmdir ogx_rmdir

#endif
