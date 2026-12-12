/*
 * ogxbox_no_arcade.c - the original Xbox has no arcade cabinet (Makefile.ogxbox only).
 *
 * src/arcade.c (docs/ARCADE.md) keeps some 4 MB of pictures in static buffers, on or off -- too
 * much of the Xbox's 64 MB. It is not built there; this is what the rest of the game asks of it,
 * the answers those of a cabinet that is off. main.c keeps [arcade] enabled from turning it on.
 */
#ifdef SWOS_OGXBOX_BUILD

#include <stddef.h>
#include "arcade.h"
#include "platform_sdl.h"

int _gArcadeMode = 0;
int _gArcadeSfxSuppressed = 0;

/* (named for the cabinet's service menu, used by others too: the live options and SWOS.ini's path,
 *  set by main.c) */
PlatformInitOptions *g_arcadeOpts = NULL;
const char          *g_arcadeIniPath = NULL;

void ArcadeMainLoop(void) {}
void Arcade_CabinetTick(void) {}
int  Arcade_DrawAttractOverlay(void) { return 0; }

void Arcade_CompositeOverlay(uint32_t *dst, int pitch, int w, int h)
{
    (void)dst; (void)pitch; (void)w; (void)h;
}

int Arcade_RenderFullScreen(uint32_t *dst, int pitch, int w, int h)
{
    (void)dst; (void)pitch; (void)w; (void)h;
    return 0;
}

#endif /* SWOS_OGXBOX_BUILD */
