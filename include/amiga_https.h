/* amiga_https.h -- one HTTPS request from the Amiga, through AmiSSL (src/amiga_https.c). */
#ifndef AMIGA_HTTPS_H
#define AMIGA_HTTPS_H
#include "swos_types.h"

enum {
    AMIGA_HTTPS_NO_AMISSL = -1,     /* no AmiSSL 6.1+ installed */
    AMIGA_HTTPS_NO_SERVER = -2,     /* no answer: the name, the connection or the TLS handshake */
    AMIGA_HTTPS_BAD_CERT  = -3,     /* the server's certificate is not one AmiSSL trusts for the host */
};

/* POST form (application/x-www-form-urlencoded) to https://host/path, the network open
 * (amiga_net_lobby.c network_open). The answer's body into out (cap bytes, 0-terminated).
 * Returns the HTTP status, or one of the above. Blocks: seconds, on a 68020 more. */
int32_t AmigaHttps_Post(const char *host, const char *path, const char *form, char *out, uint32_t cap);

#endif
