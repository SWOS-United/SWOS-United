/*
 * ogxbox_ggpo_log.cpp - GGPO-X's log on the original Xbox (Makefile.ogxbox only).
 *
 * The library's own log.cpp keeps a static buffer of 4 MB for one line -- of the Xbox's 64 MB, and
 * the log is off: smooth motion found no room for its layers (2026-12-12). The same functions,
 * written straight to the file.
 */
#include "types.h"

static FILE *logfile = NULL;

void LogFlush()
{
   if (logfile)
      fflush(logfile);
}

void Log(const char *fmt, ...)
{
   va_list args;
   va_start(args, fmt);
   Logv(fmt, args);
   va_end(args);
}

void Logv(const char *fmt, va_list args)
{
   if (!Platform::GetConfigBool("ggpo.log") || Platform::GetConfigBool("ggpo.log.ignore"))
      return;
   if (!logfile)
      logfile = fopen("D:\\ggpo.log", "w");
   if (logfile)
      Logv(logfile, fmt, args);
}

void Logv(FILE *fp, const char *fmt, va_list args)
{
   vfprintf(fp, fmt, args);
   fflush(fp);
}
