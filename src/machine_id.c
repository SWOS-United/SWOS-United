/*
 * machine_id.c -- a secret of this machine, from its hardware, for the log-in's remembered
 * password (src/online_menus.c): it goes into the key, so a SWOS.ini shared or copied to another
 * machine does not give the password away. Read each time, never stored, the same as long as the
 * machine is: Windows' MachineGuid (set when Windows is installed), Linux's machine-id, the Mac's
 * hardware UUID, the original Xbox's hard disk key (its own, burned in). 0 where there is none
 * (the Switch): no password is remembered there.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if defined(SWOS_OGXBOX_BUILD)
#include <xboxkrnl/xboxkrnl.h>
#elif defined(_WIN32)
#include <windows.h>
#elif defined(__APPLE__)
#include <unistd.h>
#include <time.h>
#endif

static void spread(const char *id, uint8_t secret[16])
{
    uint64_t h = 0xcbf29ce484222325ull;
    for (const char *c = id; *c; c++)
        if (*c > ' ')
            h = (h ^ (uint8_t)*c) * 0x100000001b3ull;
    for (int i = 0; i < 16; i++) {                  /* (splitmix64) */
        uint64_t z = (h += 0x9e3779b97f4a7c15ull);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
        secret[i] = (uint8_t)(z ^ (z >> 31));
    }
}

int MachineId_Secret(uint8_t secret[16])
{
#if defined(SWOS_OGXBOX_BUILD)
    memcpy(secret, XboxHDKey, 16);                  /* (this console's alone) */
    return 1;
#else
    char id[128] = "";
# if defined(_WIN32)
    DWORD n = sizeof id;
    if (RegGetValueA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Cryptography", "MachineGuid",
                     RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, NULL, id, &n) != ERROR_SUCCESS)
        return 0;
# elif defined(__APPLE__)
    uuid_t u;
    const struct timespec wait = { 0, 0 };
    if (gethostuuid(u, &wait) != 0)
        return 0;
    for (int i = 0; i < 16; i++)
        snprintf(id + 2 * i, 3, "%02x", u[i]);
# elif defined(__linux__) && !defined(__ANDROID__)
    FILE *f = fopen("/etc/machine-id", "rb");
    if (!f)
        f = fopen("/var/lib/dbus/machine-id", "rb");
    if (!f)
        return 0;
    size_t got = fread(id, 1, sizeof id - 1, f);
    fclose(f);
    id[got] = 0;
# else
    (void)spread;
    return 0;
# endif
    if (strlen(id) < 8)
        return 0;
    spread(id, secret);
    return 1;
#endif
}
