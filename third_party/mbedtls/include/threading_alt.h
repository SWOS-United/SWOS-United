/*
 * threading_alt.h -- SWOS United: mbedTLS's mutex type for MBEDTLS_THREADING_ALT
 * (mbedtls_config.h). The mutex is an SDL_mutex, created, locked and freed by the
 * functions https_client.c hands to mbedtls_threading_set_alt; kept as a void pointer so
 * mbedTLS's headers need nothing of SDL's.
 */
#ifndef SWOS_MBEDTLS_THREADING_ALT_H
#define SWOS_MBEDTLS_THREADING_ALT_H

typedef struct mbedtls_threading_mutex_t {
    void *mutex;        /* SDL_mutex *, NULL when not made */
} mbedtls_threading_mutex_t;

#endif
