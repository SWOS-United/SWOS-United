/* The POSIX network names the netplay code (src/p2p_link.c, src/mm_client.c, ...), GGPO-X
 * and ENet's unix.c use, on the original Xbox: nxdk's lwIP (BSD sockets, select/poll, DNS)
 * plus the few process/time calls they want next to them. Makefile.ogxbox only; the headers
 * beside this one (sys/socket.h, netinet/in.h, arpa/inet.h, netdb.h, ...) all just include it.
 * lwIP's own names: socket/bind/sendto/... and close/read/write/fcntl/ioctl are its macros
 * (LWIP_COMPAT_SOCKETS, LWIP_POSIX_SOCKETS_IO_NAMES) -- so a file including this must not
 * close() a FILE descriptor of its own; none of the netplay files do. */
#ifndef OGX_NET_H
#define OGX_NET_H

/* lwIP's own POSIX names are function-like MACROS (bind, close, read, ...): they would
 * rewrite std::bind in libc++ and SDL_RWops' read/write/close members. Off, and real
 * functions in their place below. Must come before any lwIP header. */
#define LWIP_COMPAT_SOCKETS 0
#define LWIP_POSIX_SOCKETS_IO_NAMES 0

#include <stdint.h>
#include <stddef.h>
#include <errno.h>
#include <time.h>
#include <lwip/sockets.h>
#include <lwip/netdb.h>
#include <lwip/inet.h>

#ifndef SOMAXCONN
#define SOMAXCONN 4
#endif
#ifndef PATH_MAX
#define PATH_MAX 260
#endif
#include <signal.h>
#ifndef SIGPIPE
#define SIGPIPE 13              /* (no such signal here: mbedTLS's signal(SIGPIPE, SIG_IGN) then just fails) */
#endif
typedef long           suseconds_t;
typedef unsigned long  u_long;
typedef unsigned short u_short;

#ifdef __cplusplus
extern "C" {
#endif

static inline int accept(int s, struct sockaddr *a, socklen_t *l)                 { return lwip_accept(s, a, l); }
static inline int bind(int s, const struct sockaddr *a, socklen_t l)               { return lwip_bind(s, a, l); }
static inline int shutdown(int s, int how)                                         { return lwip_shutdown(s, how); }
static inline int getpeername(int s, struct sockaddr *a, socklen_t *l)             { return lwip_getpeername(s, a, l); }
static inline int getsockname(int s, struct sockaddr *a, socklen_t *l)             { return lwip_getsockname(s, a, l); }
static inline int setsockopt(int s, int lv, int o, const void *v, socklen_t l)     { return lwip_setsockopt(s, lv, o, v, l); }
static inline int getsockopt(int s, int lv, int o, void *v, socklen_t *l)          { return lwip_getsockopt(s, lv, o, v, l); }
static inline int connect(int s, const struct sockaddr *a, socklen_t l)            { return lwip_connect(s, a, l); }
static inline int listen(int s, int b)                                             { return lwip_listen(s, b); }
/* MSG_NOSIGNAL (ENet sends and receives every datagram with it) is taken off: lwIP has no SIGPIPE to keep
 * back, yet its sendmsg and recvmsg turn the flag down as unsupported -- nothing reached the matchmaking
 * server, and lwIP said so on the screen. */
static inline ssize_t recv(int s, void *m, size_t n, int f)                        { return lwip_recv(s, m, n, f & ~MSG_NOSIGNAL); }
static inline ssize_t recvfrom(int s, void *m, size_t n, int f, struct sockaddr *a, socklen_t *l) { return lwip_recvfrom(s, m, n, f & ~MSG_NOSIGNAL, a, l); }
static inline ssize_t recvmsg(int s, struct msghdr *m, int f)                      { return lwip_recvmsg(s, m, f & ~MSG_NOSIGNAL); }
static inline ssize_t send(int s, const void *d, size_t n, int f)                  { return lwip_send(s, d, n, f & ~MSG_NOSIGNAL); }
/* A datagram goes out from one buffer of our own (src/platform_ogxbox_net.c OgxNet_SendTo): lwIP
 * hands the network card the caller's memory without a copy, piece by piece -- and nxdk's
 * driver takes at most four pieces a frame, dropping the rest without a word. ENet's datagrams
 * (a header, then a command and its data per message) have more: the log-in never left. */
ssize_t OgxNet_SendTo(int s, const struct iovec *iov, int iovcnt, int f, const struct sockaddr *a, socklen_t l);
static inline ssize_t sendto(int s, const void *d, size_t n, int f, const struct sockaddr *a, socklen_t l)
{
    struct iovec v;
    v.iov_base = (void *)d;
    v.iov_len = n;
    return OgxNet_SendTo(s, &v, 1, f & ~MSG_NOSIGNAL, a, l);
}
static inline ssize_t sendmsg(int s, const struct msghdr *m, int f)
{
    return OgxNet_SendTo(s, m->msg_iov, (int)m->msg_iovlen, f & ~MSG_NOSIGNAL,
                         (const struct sockaddr *)m->msg_name, m->msg_namelen);
}
/* Nothing may reach lwIP before the network thread has started it: its locks are not there yet, and
 * the console stands still. A name is waited for until the network is up (or has failed); a socket
 * before that is refused. */
int OgxNet_WaitUp(void);
int OgxNet_State(void);
static inline int socket(int d, int t, int p)                                      { if (OgxNet_State() != 1) { errno = ENETDOWN; return -1; } return lwip_socket(d, t, p); }
static inline int select(int n, fd_set *r, fd_set *w, fd_set *e, struct timeval *t) { return lwip_select(n, r, w, e, t); }
static inline int poll(struct pollfd *f, nfds_t n, int t)                          { return lwip_poll(f, n, t); }
static inline ssize_t read(int s, void *m, size_t n)                              { return lwip_read(s, m, n); }
static inline ssize_t write(int s, const void *d, size_t n)                        { return lwip_write(s, d, n); }
static inline int close(int s)                                                     { return lwip_close(s); }
static inline int ioctl(int s, long c, void *a)                                    { return lwip_ioctl(s, c, a); }
static inline int fcntl(int s, int c, ...)
{
    /* (only F_GETFL / F_SETFL with an int are used, as lwip_fcntl takes them) */
    __builtin_va_list ap; int v;
    __builtin_va_start(ap, c); v = c == F_SETFL ? __builtin_va_arg(ap, int) : 0; __builtin_va_end(ap);
    return lwip_fcntl(s, c, v);
}
static inline size_t strnlen(const char *s, size_t max)                            { size_t n = 0; while (n < max && s[n]) n++; return n; }
static inline const char *inet_ntop(int af, const void *s, char *d, socklen_t n)   { return lwip_inet_ntop(af, s, d, n); }
static inline int inet_pton(int af, const char *s, void *d)                        { return lwip_inet_pton(af, s, d); }
static inline struct hostent *gethostbyname(const char *n)                         { return OgxNet_WaitUp() ? lwip_gethostbyname(n) : NULL; }
static inline int getaddrinfo(const char *n, const char *s, const struct addrinfo *h, struct addrinfo **r) { return OgxNet_WaitUp() ? lwip_getaddrinfo(n, s, h, r) : EAI_FAIL; }
/* lwIP has no reverse lookup: ENet then gives the address as text (enet_address_get_host). */
static inline struct hostent *gethostbyaddr(const void *a, socklen_t l, int t)   { (void)a; (void)l; (void)t; return NULL; }
static inline void freeaddrinfo(struct addrinfo *a)                                { lwip_freeaddrinfo(a); }

typedef int pid_t;
static inline pid_t getpid(void) { return 1; }

#ifndef CLOCK_MONOTONIC
#define CLOCK_MONOTONIC 1
#define CLOCK_REALTIME  0
#endif
/* src/platform_ogxbox_net.c: the CPU's performance counter */
int clock_gettime(int clk, struct timespec *ts);
int gettimeofday(struct timeval *tv, void *tz);

/* Starts the network in the background (DHCP can take seconds): src/platform_ogxbox_net.c. */
void OgxNet_Start(void);
/* 1 once the network is up with an address, -1 if it failed, 0 while starting. */
int OgxNet_State(void);
/* The Xbox's own IPv4 address, network byte order (0 until up). */
uint32_t OgxNet_LocalIp4(void);

#ifdef __cplusplus
}
#endif

#endif
