/*
 * https_file_ogxbox.c -- a download straight to a file (SWOS United, original Xbox).
 *
 * Https_StartAsync brings a reply in memory: the buffer doubles as it comes and the body is copied
 * out of it, so the original seasons' package (12 MB) wants some 28 MB for a moment. The console
 * has about 7 MB free in the menus, and the download ended as "no connection". Here the body goes
 * to the disk as it arrives, and only one piece of it is ever in memory.
 *
 * The API client (third_party/swos-api) is used as it is: its https_client.c is compiled as part of
 * this file (Makefile.ogxbox leaves it out of its own list), for its connections, CA list and TLS set-up.
 */
#ifdef SWOS_OGXBOX_BUILD               /* (every other build compiles https_client.c itself) */
#include "../third_party/swos-api/client/src/https_client.c"
#include "https_file.h"

#ifdef SWOS_HTTPS

enum { kPiece = 16384, kHead = 8192 };

static struct {
    SDL_Thread       *thread;
    SDL_atomic_t      done, cancel;
    volatile uint32_t got, total;
    int32_t           status;
    char              url[1024], path[1024];
} F;

/* One GET, its body into F.path when it is a 200. The HTTP status or an HTTPS_E*; a redirect's address in
 * location[cap]. */
static int32_t file_request(const char *url, char *location, uint32_t cap)
{
    char host[256], port[8], value[512], *buf, *end = NULL;
    const char *path;
    Conn *c = NULL;
    FILE *f = NULL;
    uint32_t n = 0;
    int32_t ret, status = 0;

    location[0] = 0;
    if (split_url(url, host, sizeof host, port, sizeof port, &path) != 0)
        return HTTPS_EPROTO;
    if (!ca_list())
        return HTTPS_ENOCA;
    buf = (char *)malloc(kPiece + 1);
    if (!buf)
        return HTTPS_EPROTO;
    if ((ret = conn_open(host, port, &c)) != 0) {
        free(buf);
        return ret;
    }
    ret = HTTPS_ENET;
    n = (uint32_t)snprintf(buf, kPiece, "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: %s\r\nConnection: close\r\n\r\n",
                           path, host, kUserAgent);
    if (n >= kPiece || ssl_write_all(&c->ssl, (const unsigned char *)buf, n) != 0)
        goto done;
    n = 0;
    while (!end) {                      /* the head */
        const int r = mbedtls_ssl_read(&c->ssl, (unsigned char *)buf + n, kHead - n);
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE ||
            r == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET)
            continue;
        if (r <= 0)
            goto done;
        n += (uint32_t)r;
        buf[n] = 0;
        end = strstr(buf, "\r\n\r\n");
        if (!end && n >= kHead) {
            ret = HTTPS_EPROTO;
            goto done;
        }
    }
    *end = 0;
    ret = HTTPS_EPROTO;
    if (sscanf(buf, "HTTP/%*s %d", &status) != 1)
        goto done;
    if (status != 200) {
        if (status >= 300 && status < 400 && header(buf, "Location", value, sizeof value))
            snprintf(location, cap, "%s", value);
        ret = status;
        goto done;
    }
    /* (a file on the server says its length; without one a cut-off download would pass for whole) */
    if (!header(buf, "Content-Length", value, sizeof value))
        goto done;
    F.total = (uint32_t)strtoul(value, NULL, 10);
    if (!F.total || (f = fopen(F.path, "wb")) == NULL) {
        fprintf(stderr, "[https-file] cannot write %s\n", F.path);
        goto done;
    }
    ret = HTTPS_ENET;
    n -= (uint32_t)(end + 4 - buf);
    memmove(buf, end + 4, n);
    for (;;) {
        if (n && fwrite(buf, 1, n, f) != n) {
            fprintf(stderr, "[https-file] the disk took no more after %u bytes\n", (unsigned)F.got);
            ret = HTTPS_EPROTO;
            break;
        }
        F.got += n;
        n = 0;
        if (F.got >= F.total) {
            ret = F.got == F.total ? 200 : HTTPS_EPROTO;
            break;
        }
        if (SDL_AtomicGet(&F.cancel))
            break;
        const uint32_t left = F.total - F.got;
        const int r = mbedtls_ssl_read(&c->ssl, (unsigned char *)buf, left < kPiece ? left : kPiece);
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE ||
            r == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET)
            continue;
        if (r <= 0) {
            fprintf(stderr, "[https-file] the connection ended after %u of %u bytes (%d)\n", (unsigned)F.got,
                    (unsigned)F.total, r);
            break;
        }
        n = (uint32_t)r;
    }
done:
    if (f && fclose(f) != 0 && ret == 200)
        ret = HTTPS_EPROTO;
    if (f && ret != 200)
        remove(F.path);
    conn_close(c, ret > 0);
    free(buf);
    return ret;
}

static int file_main(void *arg)
{
    char location[1024];
    int32_t hop;
    (void)arg;
    SDL_SetThreadPriority(SDL_THREAD_PRIORITY_LOW);     /* (as async_main's) */
    F.status = HTTPS_ETLS;
    if (tls_ready())
        for (hop = 0; hop <= MAX_REDIRECTS; hop++) {
            F.status = file_request(F.url, location, sizeof location);
            if (F.status < 300 || F.status >= 400 || strncmp(location, "https://", 8) != 0)
                break;
            snprintf(F.url, sizeof F.url, "%s", location);
        }
    SDL_AtomicSet(&F.done, 1);
    return 0;
}

int32_t HttpsFile_Start(const char *url, const char *path)
{
    if (F.thread) {
        if (!SDL_AtomicGet(&F.done))
            return 1;
        SDL_WaitThread(F.thread, NULL);
        if (F.status == 200)            /* (one given up that had just come in whole) */
            remove(F.path);
    }
    memset(&F, 0, sizeof F);
    snprintf(F.url, sizeof F.url, "%s", url);
    snprintf(F.path, sizeof F.path, "%s", path);
    F.thread = SDL_CreateThread(file_main, "https-file", NULL);
    return F.thread ? 0 : 1;
}

int32_t HttpsFile_Take(int32_t *status)
{
    if (!F.thread || !SDL_AtomicGet(&F.done))
        return 0;
    SDL_WaitThread(F.thread, NULL);
    F.thread = NULL;
    *status = F.status;
    return 1;
}

void HttpsFile_Cancel(void) { SDL_AtomicSet(&F.cancel, 1); }

void HttpsFile_Progress(uint32_t *got, uint32_t *total)
{
    *got = F.got;
    *total = F.total;
}

#endif /* SWOS_HTTPS */
#endif /* SWOS_OGXBOX_BUILD */
