/* dirent.h for the original Xbox (nxdk has none). Makefile.ogxbox only;
 * implemented in src/platform_ogxbox.c on FindFirstFileA/FindNextFileA, so no
 * <windows.h> leaks into the game's files (custom_team.c has its own WriteFile). */
#ifndef OGXBOX_DIRENT_H
#define OGXBOX_DIRENT_H

#define DT_UNKNOWN 0
#define DT_DIR     4
#define DT_REG     8

struct dirent {
    unsigned char d_type;
    char d_name[260];
};

typedef struct ogx_dir DIR;

DIR *opendir(const char *path);
struct dirent *readdir(DIR *d);
int closedir(DIR *d);
void rewinddir(DIR *d);

#endif
