/*
 * machine_id.c -- a secret of this machine, from its hardware, for the log-in's remembered
 * password (src/online_menus.c): it goes into the key, so a SWOS.ini shared or copied to another
 * machine does not give the password away. Read each time, never stored, the same as long as the
 * machine is: Windows' MachineGuid (set when Windows is installed), Linux's machine-id, the Mac's
 * hardware UUID, the original Xbox's hard disk key (its own, burned in). Where there is none
 * (the Switch, iOS -- gethostuuid is macOS's alone -- a Linux without a machine-id), one is made once from the clock and kept beside
 * SWOS.ini as login.key -- the fallback only, never where the hardware has one.
 */
#ifdef SWOS_SDL_BUILD           /* (no log-in on the Amiga) */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <time.h>
#include <SDL.h>                /* SDL_GetPerformanceCounter: login.key's randomness */

#if defined(SWOS_OGXBOX_BUILD)
#include <xboxkrnl/xboxkrnl.h>
#elif defined(_WIN32)
#include <windows.h>
#elif defined(__APPLE__)
#include <TargetConditionals.h>
#include <unistd.h>
#elif defined(__EMSCRIPTEN__)
#include <emscripten.h>
#endif

#if defined(__EMSCRIPTEN__)
/* The browser's: 32 hex digits in the page's localStorage beside SWOS.ini (wasm/pre.js), made once
 * with the browser's own randomness. login.key beside SWOS.ini would be in MEMFS there -- /SWOS.ini
 * is, only the ini itself is copied back to localStorage (swos_io.c swos_save_commit) -- so a new
 * one came with every page load and the remembered password was refused at the next. 0: no
 * localStorage (the password is not kept then either: neither is SWOS.ini). */
EM_JS(int, web_login_key, (char *out, int cap), {
    try {
        var k = localStorage.getItem('SWOS login.key');
        if (!k || !/^[0-9a-f]{32}$/.test(k)) {
            var b = new Uint8Array(16);
            crypto.getRandomValues(b);
            k = Array.from(b, function (x) { return (x < 16 ? "0" : "") + x.toString(16); }).join("");
            localStorage.setItem('SWOS login.key', k);
            if (localStorage.getItem('SWOS login.key') !== k)
                return 0;
        }
        if (cap < 33)
            return 0;
        for (var i = 0; i < 32; i++)
            HEAPU8[out + i] = k.charCodeAt(i);
        HEAPU8[out + 32] = 0;
        return 1;
    } catch (e) {
        return 0;
    }
});
#endif

#if !defined(SWOS_OGXBOX_BUILD)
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

/* login.key beside SWOS.ini: read, or made and written the first time. 0: no SWOS.ini path, or
 * the file cannot be written. */
static int fallback_key(char *id, size_t cap)
{
    extern const char *g_arcadeIniPath;
    char path[1024];
    const char *slash, *bs;
    FILE *f;
    if (!g_arcadeIniPath || cap < 33)
        return 0;
    slash = strrchr(g_arcadeIniPath, '/');
    bs = strrchr(g_arcadeIniPath, '\\');
    if (bs && (!slash || bs > slash))
        slash = bs;
    snprintf(path, sizeof path, "%.*slogin.key", slash ? (int)(slash - g_arcadeIniPath + 1) : 0, g_arcadeIniPath);
    if ((f = fopen(path, "rb")) != NULL) {
        size_t got = fread(id, 1, 32, f);
        fclose(f);
        id[got] = 0;
        if (got == 32)
            return 1;
    }
    {   /* (the clock to the cycle, the time, where things are: unguessable enough for this) */
        uint64_t seed = (uint64_t)SDL_GetPerformanceCounter() ^ ((uint64_t)time(NULL) << 20) ^
                        (uint64_t)(uintptr_t)&seed ^ ((uint64_t)(uintptr_t)path << 32) ^ (uint64_t)clock();
        for (int i = 0; i < 16; i++) {
            uint64_t z = (seed += 0x9e3779b97f4a7c15ull ^ (uint64_t)SDL_GetPerformanceCounter());
            z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
            z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
            snprintf(id + 2 * i, 3, "%02x", (unsigned)(uint8_t)(z ^ (z >> 31)));
        }
    }
    if ((f = fopen(path, "wb")) == NULL)
        return 0;
    fwrite(id, 1, 32, f);
    fclose(f);
    return 1;
}

#endif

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
        id[0] = 0;
# elif defined(__APPLE__) && TARGET_OS_OSX
    uuid_t u;
    const struct timespec wait = { 0, 0 };
    if (gethostuuid(u, &wait) == 0)
        for (int i = 0; i < 16; i++)
            snprintf(id + 2 * i, 3, "%02x", u[i]);
# elif defined(__linux__) && !defined(__ANDROID__)
    FILE *f = fopen("/etc/machine-id", "rb");
    if (!f)
        f = fopen("/var/lib/dbus/machine-id", "rb");
    if (f) {
        size_t got = fread(id, 1, sizeof id - 1, f);
        fclose(f);
        id[got] = 0;
    }
# elif defined(__EMSCRIPTEN__)
    if (!web_login_key(id, (int)sizeof id))
        id[0] = 0;
# endif
    if (strlen(id) < 8 && !fallback_key(id, sizeof id))
        return 0;
    spread(id, secret);
    return 1;
#endif
}

#endif /* SWOS_SDL_BUILD */
