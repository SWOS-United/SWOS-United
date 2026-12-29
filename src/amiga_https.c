/*
 * amiga_https.c -- one HTTPS request from the Amiga, through AmiSSL (docs/AMIGA_NETPLAY.md, "The
 * account"): what the PC's https_client.c (mbedTLS) does for SWOS United's log-in, here with the
 * player's own AmiSSL 6 (amisslmaster.library, AmiSSL 6.1 or later: its API 47) and the TCP/IP
 * stack amiga_bsd.c has open. Built with NETPLAY=1 only, called with AmigaDOS running.
 *
 * AmiSSL is called as every library here is, by its vector offset (OsAlive_Call): its SDK's files
 * are not copied into the project, only the numbers below are (from its sfd/amissl_lib.sfd, API 47).
 * The server's certificate is checked against AmiSSL's own CA list (AmiSSL:Certs), and its name
 * against the host's: the password goes nowhere else.
 */
#include "swos_types.h"

#if !defined(SWOS_SDL_BUILD) && defined(SWOS_AMIGA_NETPLAY)

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "amiga_bsd.h"
#include "amiga_https.h"
#include "amiga_os_alive.h"

#define SYSBASE (*(uint32_t *)4)
#define U(p)    ((uint32_t)(p))
#define CALL(base, lvo, ...) OsAlive_Call((uint32_t)(base), lvo, &(const OsRegs){ __VA_ARGS__ })

/* amisslmaster.library */
enum { kMasterVersion = 5, kApiVersion = 47 /* AMISSL_V41x: AmiSSL 6.1+ */ };
enum { LVO_OpenAmiSSLTagList = -60, LVO_CloseAmiSSL = -42 };
/* its tags (TAG_USER + n) */
#define TAG_DONE                    0u
#define AmiSSL_SocketBase           0x80000001u
#define AmiSSL_ErrNoPtr             0x8000000Bu
#define AmiSSL_UsesOpenSSLStructs   0x8000000Cu
#define AmiSSL_GetAmiSSLBase        0x8000000Du
/* amissl.library, API 47 */
enum {
    LVO_SSL_CTX_new = -6072, LVO_SSL_CTX_free = -6078, LVO_SSL_set_fd = -6186,
    LVO_SSL_CTX_set_verify = -6474, LVO_SSL_new = -6546, LVO_SSL_free = -6582, LVO_SSL_connect = -6594,
    LVO_SSL_read = -6600, LVO_SSL_write = -6612, LVO_SSL_ctrl = -6618, LVO_SSL_shutdown = -6678,
    LVO_SSL_CTX_set_default_verify_paths = -6846, LVO_SSL_get_verify_result = -6894,
    LVO_X509_VERIFY_PARAM_set1_host = -16086, LVO_SSL_get0_param = -16284, LVO_TLS_client_method = -18132,
};
#define SSL_VERIFY_PEER                 1
#define SSL_CTRL_SET_TLSEXT_HOSTNAME    55
#define TLSEXT_NAMETYPE_host_name       0

/* bsdsocket.library (amiga_bsd.c has the library open) */
enum { LVO_connect = -54, LVO_setsockopt = -90 };
extern int socket(int f, int t, int p);
extern int close(int s);
extern uint32_t Bsd_HostByName(const char *name);

static int32_t s_errno;

static int32_t tcp_open(const char *host, uint16_t port)
{
    struct { uint8_t len, family; uint16_t port; uint32_t addr; uint8_t zero[8]; } to;
    const struct { uint32_t sec, usec; } wait = { 15, 0 };
    const uint32_t addr = Bsd_HostByName(host);
    int s;
    if (!addr)
        return -1;
    if ((s = socket(2, 1, 0)) < 0)                          /* AF_INET, SOCK_STREAM */
        return -1;
    memset(&to, 0, sizeof to);
    to.len = sizeof to;
    to.family = 2;
    to.port = port;
    to.addr = addr;
    /* no answer for 15 s: given up (SO_SNDTIMEO, SO_RCVTIMEO) */
    CALL(Bsd_SocketBase(), LVO_setsockopt, .d0 = (uint32_t)s, .d1 = 0xFFFF, .d2 = 0x1005, .a0 = U(&wait), .d3 = sizeof wait);
    CALL(Bsd_SocketBase(), LVO_setsockopt, .d0 = (uint32_t)s, .d1 = 0xFFFF, .d2 = 0x1006, .a0 = U(&wait), .d3 = sizeof wait);
    if ((int32_t)CALL(Bsd_SocketBase(), LVO_connect, .d0 = (uint32_t)s, .a0 = U(&to), .d1 = sizeof to) != 0) {
        close(s);
        return -1;
    }
    return s;
}

/* "Transfer-Encoding: chunked": the chunks' data joined, in place. */
static uint32_t unchunk(char *body, uint32_t n)
{
    char *in = body, *out = body, *end = body + n;
    for (;;) {
        uint32_t size = 0;
        while (in < end && ((*in >= '0' && *in <= '9') || (*in >= 'a' && *in <= 'f') || (*in >= 'A' && *in <= 'F'))) {
            size = size * 16 + (uint32_t)(*in <= '9' ? *in - '0' : (*in | 0x20) - 'a' + 10);
            in++;
        }
        while (in < end && *in != '\n') in++;
        if (in < end) in++;
        if (size == 0 || (uint32_t)(end - in) < size)
            break;
        memmove(out, in, size);
        out += size;
        in += size + 2;                                     /* (the chunk's CRLF) */
        if (in >= end)
            break;
    }
    *out = 0;
    return (uint32_t)(out - body);
}

static int32_t header_says(const char *head, const char *line)
{
    for (const char *p = head; *p; p++) {
        const char *a = p, *b = line;
        while (*b && ((*a | 0x20) == (*b | 0x20))) { a++; b++; }
        if (!*b)
            return 1;
    }
    return 0;
}

int32_t AmigaHttps_Post(const char *host, const char *path, const char *form, char *out, uint32_t cap)
{
    uint32_t master, ssl = 0, method, ctx = 0, conn = 0;
    int32_t status = AMIGA_HTTPS_NO_SERVER, sock = -1;
    uint32_t got = 0;
    char *req;
    const uint32_t reqCap = (uint32_t)strlen(form) + strlen(path) + strlen(host) + 300;

    out[0] = 0;
    master = CALL(SYSBASE, -552, .a1 = U("amisslmaster.library"), .d0 = kMasterVersion);
    if (!master) {
        fprintf(stderr, "[https] no amisslmaster.library (version %d or later)\n", (int)kMasterVersion);
        return AMIGA_HTTPS_NO_AMISSL;
    }
    {
        const uint32_t tags[] = { AmiSSL_UsesOpenSSLStructs, 0, AmiSSL_GetAmiSSLBase, U(&ssl),
                                  AmiSSL_SocketBase, Bsd_SocketBase(), AmiSSL_ErrNoPtr, U(&s_errno), TAG_DONE };
        const uint32_t rc = CALL(master, LVO_OpenAmiSSLTagList, .d0 = kApiVersion, .a0 = U(tags));
        if (rc != 0 || !ssl) {
            fprintf(stderr, "[https] AmiSSL did not open for API %d: %d, base %08x\n", (int)kApiVersion, (int)rc, (unsigned)ssl);
            CALL(SYSBASE, -414, .a1 = master);              /* CloseLibrary */
            return AMIGA_HTTPS_NO_AMISSL;
        }
    }
    req = (char *)malloc(reqCap);
    method = CALL(ssl, LVO_TLS_client_method, 0);
    ctx = method ? CALL(ssl, LVO_SSL_CTX_new, .a0 = method) : 0;
    if (!req || !ctx)
        goto done;
    CALL(ssl, LVO_SSL_CTX_set_verify, .a0 = ctx, .d0 = SSL_VERIFY_PEER, .a1 = 0);
    CALL(ssl, LVO_SSL_CTX_set_default_verify_paths, .a0 = ctx);
    if ((sock = tcp_open(host, 443)) < 0)
        goto done;
    if (!(conn = CALL(ssl, LVO_SSL_new, .a0 = ctx)))
        goto done;
    CALL(ssl, LVO_SSL_set_fd, .a0 = conn, .d0 = (uint32_t)sock);
    CALL(ssl, LVO_SSL_ctrl, .a0 = conn, .d0 = SSL_CTRL_SET_TLSEXT_HOSTNAME, .d1 = TLSEXT_NAMETYPE_host_name, .a1 = U(host));
    CALL(ssl, LVO_X509_VERIFY_PARAM_set1_host, .a0 = CALL(ssl, LVO_SSL_get0_param, .a0 = conn), .a1 = U(host), .d0 = 0);
    if ((int32_t)CALL(ssl, LVO_SSL_connect, .a0 = conn) != 1) {
        status = CALL(ssl, LVO_SSL_get_verify_result, .a0 = conn) != 0 ? AMIGA_HTTPS_BAD_CERT : AMIGA_HTTPS_NO_SERVER;
        fprintf(stderr, "[https] the TLS handshake with %s failed (verify %d, errno %d)\n", host,
                (int)CALL(ssl, LVO_SSL_get_verify_result, .a0 = conn), (int)s_errno);
        goto done;
    }
    snprintf(req, reqCap, "POST %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: SWOSUnited/1 (Amiga)\r\nConnection: close\r\n"
             "Content-Type: application/x-www-form-urlencoded\r\nContent-Length: %u\r\n\r\n%s",
             path, host, (unsigned)strlen(form), form);
    {
        const int32_t n = (int32_t)strlen(req);
        const int32_t sent = (int32_t)CALL(ssl, LVO_SSL_write, .a0 = conn, .a1 = U(req), .d0 = (uint32_t)n);
        memset(req, 0, (size_t)reqCap);                     /* (the password) */
        if (sent != n)
            goto done;
    }
    for (;;) {                                              /* the whole answer: the server closes */
        int32_t n;
        if (got + 1 >= cap)
            break;
        n = (int32_t)CALL(ssl, LVO_SSL_read, .a0 = conn, .a1 = U(out + got), .d0 = cap - 1 - got);
        if (n <= 0)
            break;
        got += (uint32_t)n;
    }
    out[got] = 0;
    CALL(ssl, LVO_SSL_shutdown, .a0 = conn);
    {
        char *body = strstr(out, "\r\n\r\n");
        if (strncmp(out, "HTTP/1.", 7) != 0 || !body)
            goto done;
        status = atoi(out + 9);
        *body = 0;
        body += 4;
        got = (uint32_t)(out + got - body);
        if (header_says(out, "transfer-encoding: chunked"))
            got = unchunk(body, got);
        memmove(out, body, got);
        out[got] = 0;
    }
done:
    if (req) free(req);
    if (conn) CALL(ssl, LVO_SSL_free, .a0 = conn);
    if (sock >= 0) close(sock);
    if (ctx) CALL(ssl, LVO_SSL_CTX_free, .a0 = ctx);
    CALL(master, LVO_CloseAmiSSL, 0);
    CALL(SYSBASE, -414, .a1 = master);
    return status;
}

#endif
