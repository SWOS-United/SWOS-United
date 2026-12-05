/* mbedTLS on the original Xbox (Makefile.ogxbox: MBEDTLS_USER_CONFIG_FILE, for mbedTLS and the
 * game's files that include it alike). The Pentium III has neither AES-NI nor SSE2; the time
 * in milliseconds comes from src/platform_ogxbox_net.c. */
#undef MBEDTLS_AESNI_C
#undef MBEDTLS_PADLOCK_C
#define MBEDTLS_PLATFORM_MS_TIME_ALT
