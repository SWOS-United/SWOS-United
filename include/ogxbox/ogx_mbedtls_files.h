/* mbedTLS's own file reads (the CA list, cacert.pem: x509_crt_parse_file) go through the
 * game's path layer as every other file does: nxdk has no working directory, so "./assets/x"
 * must become "D:\assets\x" (include/swos_platform.h, src/platform_ogxbox.c ogx_fopen).
 * Forced into mbedTLS's objects only (Makefile.ogxbox). */
#include <stdio.h>
FILE *ogx_fopen(const char *path, const char *mode);
#define fopen(p, m) ogx_fopen((p), (m))
