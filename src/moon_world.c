/*
 * moon_world.c -- MOON: the 1996 demo's moon soccer as a world of its own (SWOS United).
 *
 * Sensible World of Moon Soccer (Amiga Action's cover disk, 1996) was 96/97's game with three of
 * its countries made planets: England MOON, Italy MERCURY, Scotland VENUS, their clubs the demo's
 * (scrambled names), Europe the MILKY WAY, the world the UNIVERSE. Every other country and
 * continent stood in the lists as before, its name scrambled, and would not open.
 *
 * Here it is OPTIONS -> WORLD's last ORIGINAL, originals/orig-moon: its teams and its names (the
 * planets', the leagues' and cups', the scrambled ones: data_json/translations, made by
 * scripts/make_originals_package.py) are a team database's, played as one is (src/teamdb.c,
 * src/translations.c); a save or career made in it is MOON's (its "season"). What the data cannot
 * say is this file's: which countries and continents open. SDL builds.
 */
#include "game_types.h"

#ifdef SWOS_SDL_BUILD

#include <stdio.h>
#include <string.h>

#include "career_seasons.h"
#include "dos_mode.h"
#include "moon_world.h"
#include "platform_sdl.h"

int32_t Moon_Active(void)
{
    const char *slug = CareerSeasons_RunningSlug();
    return slug && strcmp(slug, MOON_SLUG) == 0;
}

/* A country or a continent of a team list (src/teams.c): in MOON only the three planets and the
 * MILKY WAY open, as in the demo -- the rest are there, scrambled, and a press does nothing. */
int32_t Moon_Opens(uint8_t entry)
{
    if (!Moon_Active())
        return 1;
    if (entry >= CN_EUROPE && entry <= CN_OCEANIA)
        return entry == CN_EUROPE;
    if (entry >= CN_EUROPE)                 /* (the world, the custom teams: not countries) */
        return 1;
    return entry == MOON_COUNTRY_MOON || entry == MOON_COUNTRY_MERCURY || entry == MOON_COUNTRY_VENUS;
}

/* The match's physics: MOON's while MOON is played -- the moon's gravity, the Amiga's game
 * (dos_gameplay.c GAMEPLAY_MOON) -- whatever OPTIONS -> GAMEPLAY says, which no longer offers it;
 * the player's style again when another world is chosen. Borrowed, as the online lobby borrows the
 * host's: SWOS.ini keeps the player's. After every install of the world and its mods (frontend.c
 * at the start, world_switch.c install_all). */
void Moon_ApplyStyle(void)
{
    extern void GameplayStyle_Set(int style, int persist);
    extern int _gGameplayStyle;
    extern PlatformInitOptions *g_arcadeOpts;
    if (Moon_Active()) {
        if (_gGameplayStyle != GAMEPLAY_MOON) {
            GameplayStyle_Set(GAMEPLAY_MOON, 0);
            fprintf(stderr, "[moon] the moon's physics (GAMEPLAY MOON) while MOON is played\n");
        }
    } else if (_gGameplayStyle == GAMEPLAY_MOON && g_arcadeOpts) {
        GameplayStyle_Set(g_arcadeOpts->dos_gameplay != GAMEPLAY_MOON ? g_arcadeOpts->dos_gameplay
                                                                      : GAMEPLAY_AMIGA, 0);
        fprintf(stderr, "[moon] MOON left: the player's style again\n");
    }
}

#endif
