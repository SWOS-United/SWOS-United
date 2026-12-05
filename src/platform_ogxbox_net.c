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

extern struct netif *g_pnetif;

static volatile LONG s_state;          /* 0 starting / not started, 1 up, -1 failed */
static volatile LONG s_started;

static DWORD WINAPI net_thread(LPVOID unused)
{
    (void)unused;
    int r = nxNetInit(NULL);
    if (r == 0 && g_pnetif) {
        fprintf(stderr, "[ogxbox-net] up: %s\n", ip4addr_ntoa(netif_ip4_addr(g_pnetif)));
        InterlockedExchange(&s_state, 1);
    } else {
        fprintf(stderr, "[ogxbox-net] no network (nxNetInit %d: %s)\n", r,
                r == -2 ? "no DHCP lease within 10 s" : "no link or no settings");
        InterlockedExchange(&s_state, -1);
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
