/*
 * platform_ogxbox_net.c - the network on the original Xbox (Makefile.ogxbox only).
 *
 * nxdk's lwIP carries the netplay code unchanged (include/ogxbox/ogx_net.h maps the POSIX
 * names). Here: starting it, and the two time calls GGPO-X and ENet's unix.c want.
 *
 * nxNetInit(NULL) takes the dashboard's network settings (DHCP or the manual address and
 * DNS) and, with DHCP, waits up to ten seconds for a lease -- so it runs on a thread of its
 * own, started once at start-up: the menus never wait for it, and by the time someone
 * opens MULTIPLAYER it is normally long up.
 */
#ifdef SWOS_OGXBOX_BUILD

#include "ogx_net.h"          /* (first: it sets lwIP's options for the headers below) */
#include <windows.h>
#include <stdio.h>
#include <nxdk/net.h>
#include <lwip/netif.h>
#include <lwip/ip4_addr.h>
#include <lwip/netifapi.h>
#include <lwip/dhcp.h>
#include <nvnetdrv.h>
#include <stdlib.h>
#include <xboxkrnl/xboxkrnl.h>
#include "https_client.h"

extern struct netif *g_pnetif;

static volatile LONG s_state;          /* 0 starting / not started, 1 up, -1 failed */
static volatile LONG s_started;

/* SWOS_NET_TEST=<https url> (SWOS.env): once the network is up, six requests for it at once, as the
 * lobby asks, then -- their connections still kept -- how many more sockets there are. */
static void net_test(const char *url)
{
    static HttpsReply r[6];
    const char *u[6];
    int s[MEMP_NUM_NETCONN], n = 0;
    MM_STATISTICS m;
    for (int i = 0; i < 6; i++)
        u[i] = url;
    for (int round = 0; round < 3; round++) {
        const DWORD at = GetTickCount();
        Https_RequestMany(u, 6, r);
        m.Length = sizeof m;
        MmQueryStatistics(&m);
        fprintf(stderr, "[net-test] six at once: %d %d %d %d %d %d in %u ms, %u KB free\n", (int)r[0].status,
                (int)r[1].status, (int)r[2].status, (int)r[3].status, (int)r[4].status, (int)r[5].status,
                (unsigned)(GetTickCount() - at), (unsigned)(m.AvailablePages * 4));
        for (int i = 0; i < 6; i++)
            Https_Free(&r[i]);
    }
    while (n < MEMP_NUM_NETCONN && (s[n] = socket(AF_INET, SOCK_DGRAM, 0)) >= 0)
        n++;
    fprintf(stderr, "[net-test] %d more sockets of %d\n", n, MEMP_NUM_NETCONN);
    while (n > 0)
        close(s[--n]);
}

/* The cable, looked at until there is an address: the driver asks the network chip for it once, as
 * it starts, and after a restart (the box reboots into the game) the chip may still be settling --
 * lwIP then thinks there is no cable and never asks for an address. */
static DWORD WINAPI link_thread(LPVOID unused)
{
    (void)unused;
    while (s_state != 1) {
        Sleep(500);
        if (g_pnetif && netif_is_up(g_pnetif) && !netif_is_link_up(g_pnetif) && nvnetdrv_is_link_up()) {
            fprintf(stderr, "[ogxbox-net] the cable is there now\n");
            netifapi_netif_set_link_up(g_pnetif);
        }
    }
    return 0;
}

/* No address within nxNetInit's ten seconds: that is not the end of it -- one that comes later counts,
 * and it is asked for anew every 15 s. */
static void wait_for_address(void)
{
    for (int s = 1; !dhcp_supplied_address(g_pnetif); s++) {
        Sleep(1000);
        if (s % 15 == 0 && !dhcp_supplied_address(g_pnetif)) {
            if (s <= 60)
                fprintf(stderr, "[ogxbox-net] still no address (cable %s): asked again\n",
                        netif_is_link_up(g_pnetif) ? "in" : "out");
            netifapi_dhcp_release_and_stop(g_pnetif);
            netifapi_dhcp_start(g_pnetif);
        }
    }
    fprintf(stderr, "[ogxbox-net] up, late: %s\n", ip4addr_ntoa(netif_ip4_addr(g_pnetif)));
    InterlockedExchange(&s_state, 1);
}

/* Before the box reboots (Ogx_Relaunch, Ogx_QuitToDashboard): the card's sending and receiving
 * stopped -- left running, it went on into the memory of what came next. */
void OgxNet_Stop(void)
{
    if (g_pnetif && netif_is_up(g_pnetif))
        nvnetdrv_stop_txrx();
}

static DWORD WINAPI net_thread(LPVOID unused)
{
    (void)unused;
    HANDLE t = CreateThread(NULL, 0, link_thread, NULL, 0, NULL);
    if (t)
        CloseHandle(t);
    int r = nxNetInit(NULL);
    if (r == 0 && g_pnetif) {
        fprintf(stderr, "[ogxbox-net] up: %s\n", ip4addr_ntoa(netif_ip4_addr(g_pnetif)));
        InterlockedExchange(&s_state, 1);
        if (getenv("SWOS_NET_TEST"))
            net_test(getenv("SWOS_NET_TEST"));
    } else {
        fprintf(stderr, "[ogxbox-net] no network (nxNetInit %d: %s; cable %s)\n", r,
                r == -2 ? "no DHCP lease within 10 s" : "no link or no settings",
                g_pnetif && netif_is_link_up(g_pnetif) ? "in" : "out");
        InterlockedExchange(&s_state, -1);
        if (r == -2 && g_pnetif)
            wait_for_address();
    }
    return 0;
}

void OgxNet_Start(void)
{
    if (InterlockedExchange(&s_started, 1))
        return;
    HANDLE t = CreateThread(NULL, 0, net_thread, NULL, 0, NULL);
    if (t)
        CloseHandle(t);
    else
        InterlockedExchange(&s_state, -1);
}

int OgxNet_State(void)
{
    return (int)s_state;
}

/* For a name look-up (ogx_net.h): waits while the network starts -- DHCP's ten seconds and some --,
 * 1 once it is up. The world data check asks its server before main() has even started it. */
int OgxNet_WaitUp(void)
{
    for (int i = 0; i < 1000 && s_state == 0; i++)
        Sleep(20);
    return s_state == 1;
}

uint32_t OgxNet_LocalIp4(void)
{
    if (s_state != 1 || !g_pnetif)
        return 0;
    return ip4_addr_get_u32(netif_ip4_addr(g_pnetif));
}

int clock_gettime(int clk, struct timespec *ts)
{
    static LARGE_INTEGER freq;
    LARGE_INTEGER c;
    (void)clk;
    if (!freq.QuadPart)
        QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&c);
    ts->tv_sec = (time_t)(c.QuadPart / freq.QuadPart);
    ts->tv_nsec = (long)((c.QuadPart % freq.QuadPart) * 1000000000LL / freq.QuadPart);
    return 0;
}

int gettimeofday(struct timeval *tv, void *tz)
{
    struct timespec ts;
    (void)tz;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    tv->tv_sec = (long)ts.tv_sec;
    tv->tv_usec = ts.tv_nsec / 1000;
    return 0;
}

#endif /* SWOS_OGXBOX_BUILD */

#ifdef SWOS_OGXBOX_BUILD
/* mbedTLS's entropy (MBEDTLS_ENTROPY_HARDWARE_ALT, Makefile.ogxbox): the Xbox has no random
 * source of its own, so this one is timing jitter -- the CPU's cycle counter read round a short
 * busy loop many times, its low bits being what varies (cache, bus and interrupt timing), mixed
 * with the clock and the performance counter. mbedTLS hashes it all into its seed. */
#include <stddef.h>
int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen)
{
    LARGE_INTEGER pc;
    (void)data;
    QueryPerformanceCounter(&pc);
    uint32_t acc = (uint32_t)pc.QuadPart ^ (uint32_t)time(NULL) * 2654435761u;
    for (size_t i = 0; i < len; i++) {
        uint8_t b = 0;
        for (int bit = 0; bit < 8; bit++) {
            uint64_t t0 = __rdtsc();
            volatile uint32_t spin = acc;
            for (int k = 0; k < 64 + (int)(acc & 31); k++)
                spin = spin * 1103515245u + 12345u;
            uint64_t t1 = __rdtsc();
            acc = (acc << 5 | acc >> 27) ^ (uint32_t)(t1 - t0) ^ spin;
            b = (uint8_t)(b << 1 | (((t1 - t0) ^ (t1 - t0) >> 3) & 1));
        }
        output[i] = b ^ (uint8_t)acc;
    }
    *olen = len;
    return 0;
}
#endif

#ifdef SWOS_OGXBOX_BUILD
/* mbedTLS's milliseconds (MBEDTLS_PLATFORM_MS_TIME_ALT, include/ogxbox/ogx_mbedtls_config.h). */
int64_t mbedtls_ms_time(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
#endif

#ifdef SWOS_OGXBOX_BUILD
/* sendto/sendmsg (include/ogx_net.h): the pieces copied into one buffer of a ring, then sent
 * from it as one. One buffer, as nxdk's network driver takes at most four pieces a frame (lwIP's
 * headers being one); a ring, as lwIP lends the card the memory instead of copying it, and the
 * card reads it after the call has returned -- a buffer is used again only 64 datagrams later,
 * long after it has gone out. A stream socket (TCP) copies of its own: straight through. */
enum { kTxSlots = 64, kTxSlot = 2048 };
static uint8_t s_tx[kTxSlots][kTxSlot];
static volatile LONG s_txNext;

ssize_t OgxNet_SendTo(int s, const struct iovec *iov, int iovcnt, int f, const struct sockaddr *a, socklen_t l)
{
    int type = 0;
    socklen_t tl = sizeof type;
    size_t total = 0;
    for (int i = 0; i < iovcnt; i++)
        total += iov[i].iov_len;
    if (lwip_getsockopt(s, SOL_SOCKET, SO_TYPE, &type, &tl) != 0 || type != SOCK_DGRAM ||
        total > kTxSlot) {
        struct msghdr m;
        memset(&m, 0, sizeof m);
        m.msg_name = (void *)a;
        m.msg_namelen = l;
        m.msg_iov = (struct iovec *)iov;
        m.msg_iovlen = iovcnt;
        return lwip_sendmsg(s, &m, f);
    }
    uint8_t *buf = s_tx[(InterlockedIncrement(&s_txNext) - 1) % kTxSlots];
    size_t at = 0;
    for (int i = 0; i < iovcnt; i++) {
        memcpy(buf + at, iov[i].iov_base, iov[i].iov_len);
        at += iov[i].iov_len;
    }
    return lwip_sendto(s, buf, total, f, a, l);
}
#endif
