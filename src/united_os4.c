/*
 * united_os4.c -- what SWOS United's online part needs of AmigaOS 4 (Makefile.ppc-amigaos).
 */
#include <stdint.h>
#ifdef __amigaos4__
#include <stddef.h>
#include <unistd.h>

/* mbedTLS's random source (MBEDTLS_ENTROPY_HARDWARE_ALT): the system's. No answer is an error, and the
 * connection is not made: never a weaker source in its place. */
int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen)
{
    (void)data;
    *olen = 0;
    if (len > 256)
        len = 256;              /* (getentropy's most) */
    if (getentropy(output, len) != 0)
        return -0x003C;         /* MBEDTLS_ERR_ENTROPY_SOURCE_FAILED */
    *olen = len;
    return 0;
}
#endif
