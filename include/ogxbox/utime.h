/* utime.h for the original Xbox: nxdk has none. Makefile.ogxbox only; implemented in
 * src/platform_ogxbox.c (SetFileTime). */
#ifndef OGXBOX_UTIME_H
#define OGXBOX_UTIME_H

#include <time.h>

struct utimbuf {
    time_t actime;
    time_t modtime;
};

#ifdef __cplusplus
extern "C" {
#endif
int ogx_utime(const char *path, const struct utimbuf *t);
#ifdef __cplusplus
}
#endif
#define utime(p, t) ogx_utime((p), (t))

#endif
