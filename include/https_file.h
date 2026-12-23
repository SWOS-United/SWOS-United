/*
 * https_file.h -- a download straight to a file, for a console without the memory to hold it
 * (src/https_file_ogxbox.c). One at a time.
 */
#ifndef HTTPS_FILE_H
#define HTTPS_FILE_H

#include "swos_types.h"

/* GET `url` into the file `path`, on a thread of its own. 0 started, 1 busy (one cancelled still ends). */
int32_t HttpsFile_Start(const char *url, const char *path);
/* 1 it has ended: *status 200 the file is there whole; else the HTTP status or an HTTPS_E*, and no file. */
int32_t HttpsFile_Take(int32_t *status);
void    HttpsFile_Cancel(void);         /* (it ends by itself, its file removed) */
void    HttpsFile_Progress(uint32_t *got, uint32_t *total);

#endif
