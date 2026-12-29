/*
 * moon_world.c -- MOON: Sensible World of Moon Soccer, the 1994 demo, as a world of its own (SWOS United).
 *
 * Sensible World of Moon Soccer (Amiga Action's cover disk, issue 65, 1994) was the game
 * with three of its countries made planets: England MOON, Italy MERCURY, Scotland VENUS, their clubs the demo's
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

/* What a recording being watched was played on, for its pictures alone: 1 the moon, 0 a world with
 * grass, -1 none is watched (Moon_PlaybackBegin). */
static int32_t s_shown = -1;

/* The pitch on screen is the moon's: a match's in MOON, and a moon match watched again whatever world
 * is played -- and any other match watched again in MOON is on its own grass. */
int32_t Moon_OnPitch(void)
{
    return s_shown >= 0 ? s_shown : Moon_Active();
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

/* A planet's nationality code (its 3 letters, not terminated: teamdb.json's nationality_codes, the
 * demo's LUN, ...): in MOON a club's country is shown so, as the demo shows its players' (Redhair,
 * 2026-12-11). NULL for any other country, or outside MOON. */
const uint8_t *Moon_CountryCode(uint8_t country)
{
    extern uint8_t _shortCountryNames[];
    if (!Moon_Active())
        return NULL;
    switch (country) {
    case MOON_COUNTRY_MOON:    return _shortCountryNames + 8 * 3;      /* (England's nationality) */
    case MOON_COUNTRY_MERCURY: return _shortCountryNames + 18 * 3;     /* (Italy's) */
    case MOON_COUNTRY_VENUS:   return _shortCountryNames + 31 * 3;     /* (Scotland's) */
    default:                   return NULL;
    }
}

/* The demo's blues for SWOS United's purples (the owner's idea, 2026-12-10): a colour with no green
 * and more blue than red, (r, 0, b), takes the hue of #001166 at its own blue -- (0, b / 6, b) --:
 * the backdrop's ball and lines, the menus' purple frames; everything else stays. 8-bit
 * components (menu_backgrounds.c). */
void Moon_Rgb(uint8_t *rgb)
{
    if (rgb[2] > rgb[0] && rgb[1] <= rgb[0] / 8 + 2) {
        rgb[1] = (uint8_t)((rgb[2] + 3) / 6);
        rgb[0] = 0;
    }
}

/* The menus' own sixteen colours (_menuPalette 0-15, 12-bit) in MOON's blues, or back: the same
 * rule, the kits' entries above them untouched. */
static void menu_colours(int32_t moon)
{
    extern uint16_t _menuPalette[];
    static uint16_t kept[16];
    static int32_t shown;               /* (MOON's in the palette now) */
    if (moon == shown)
        return;
    for (int32_t i = 0; i < 16; i++) {
        if (moon) {
            const uint16_t v = _menuPalette[i];
            const int32_t r = (v >> 8) & 15, g = (v >> 4) & 15, b = v & 15;
            kept[i] = v;
            if (b > r && g == 0 && r)
                _menuPalette[i] = (uint16_t)((((b + 3) / 6) << 4) | b);
        } else {
            _menuPalette[i] = kept[i];
        }
    }
    shown = moon;
}

/* MOON's crater pitch, the demo's SWCPITCH.MAP (scripts/make_originals_package.py: originals/
 * orig-moon/moon/, read through the season's mod), while the pitch shown is the moon's (Moon_OnPitch) and
 * the file is there -- in another world it is found in MOON's own folder (swos_io.c) --; else
 * NULL, the pitch the game would play (pitch.c, match_setup.c: its colours). The Amiga tiers draw it
 * (OCS/ECS and PC/AGA: pitch.c finds a map's depth itself, the demo's is 4bpp). */
const char *Moon_PitchFile(void)
{
    extern int swos_data_exists(const char *rel);
    extern int _gDosGraphics;
    static const char kFile[] = MOON_PITCH_FILE;
    /* (MATCH GRAPHICS 2020/DLC, or a SWOS.ini's dos: the PC's pitch renderer, which draws the PC's
     * PITCHn.DAT/.BLK, not an Amiga map -- its own pitch, till the crater one is made for it) */
    return Moon_OnPitch() && !_gDosGraphics && swos_data_exists(kFile) ? kFile : NULL;
}

/* MOON's menu music, the demo's MENMUSIC.MOD (originals/orig-moon/moon/), while MOON is played and
 * the file is there, whatever MENU MUSIC says but OFF (audio.c TryPlayMusic, src/mod_player.c);
 * else NULL. */
const char *Moon_MenuMusic(void)
{
    extern int swos_data_exists(const char *rel);
    static const char kFile[] = "moon/MENMUSIC.MOD";
    return Moon_Active() && swos_data_exists(kFile) ? kFile : NULL;
}

/* VENUS's leagues, Scotland's: the record has no names of its own (it takes the ones every such
 * country shares: PREMIER DIVISION, DIVISION 1), so a translation cannot give them. The demo's
 * VENUS LEAGUE for its first, VENUS LEAGUE 2 for its second (Redhair, 2026-12-10), set on the
 * record while MOON is played; a world switch brings the record back as compiled (world_switch.c),
 * and leaving MOON clears them here too. */
static void venus_leagues(int32_t moon)
{
    extern CompetitionLeague _scottishLeague;
    static char kFirst[] = "VENUS LEAGUE", kSecond[] = "VENUS LEAGUE 2";
    char **n = _scottishLeague.name;
    if (moon) {
        n[0] = n[1] = kFirst;
        n[2] = n[3] = kSecond;
    } else if (n[0] == kFirst) {
        n[0] = n[1] = n[2] = n[3] = NULL;
    }
}

/* MATCH GRAPHICS while MOON is played: the Amiga 500's (OCS/ECS, its files there; else the AGA's) --
 * the demo's crater pitch is an Amiga map, and the demo an Amiga 500's game (Redhair, 2026-12-10).
 * For the run, nothing written: left, the player's tier again. (The match's art is taken at each
 * match's start: pitch.c, color_sprites.c, swos_io.c's OCS redirect -- no restart needed.) */
static void graphics_follows(int32_t moon)
{
    extern int _gDosGraphics, _gOcsGraphics;
    extern int swos_data_exists(const char *rel);
    static int32_t forced;
    static int keptDos, keptOcs;
    if (moon == forced)
        return;
    forced = moon;
    if (moon) {
        keptDos = _gDosGraphics;
        keptOcs = _gOcsGraphics;
        _gDosGraphics = 0;
        _gOcsGraphics = swos_data_exists("grafs/swcpich1.map");
    } else {
        _gDosGraphics = keptDos;
        _gOcsGraphics = keptOcs;
    }
    fprintf(stderr, "[moon] match graphics: %s (%s)\n",
            _gDosGraphics ? "the PC's" : _gOcsGraphics ? "OCS/ECS" : "PC/AGA", moon ? "MOON's" : "MOON left");
}

/* The highlights in memory (_hilFileBuffer) were played on the moon: 1, not: 0, -1 not known (a file
 * from before it was kept: as the world played, as ever). Set by the match (game_loop.c) and by the
 * file loaded (file_io.c, save_format_json.c). */
static int32_t s_highlights = -1;
void    Moon_SetHighlights(int32_t moon) { s_highlights = moon; }
int32_t Moon_Highlights(void)            { return s_highlights; }

/* And the gameplay style they were played in, GAMEPLAY_* (dos_mode.h); -1 not known. Set there too. */
static int32_t s_highlightsStyle = -1;
void    Highlights_SetStyle(int32_t style) { s_highlightsStyle = style; }
int32_t Highlights_Style(void)             { return s_highlightsStyle; }

/* Around the viewer (game_loop.c ViewHighlights): a recording is shown on the pitch it was played on,
 * with the graphics that go with it (graphics_follows). Pictures only: the world, the physics and
 * SWOS.ini are left alone. A moon match without the crater pitch installed: on grass. */
void Moon_PlaybackBegin(void)
{
    extern int swos_data_exists(const char *rel);
    extern int32_t ReplayV2_OnMoon(void);           /* a .SRP's: 1, 0; -1 none loaded */
    extern uint8_t *_rplBufferPtr;                  /* (a .RPL, SWOS 2020's or the PC's) */
    const int32_t srp = ReplayV2_OnMoon();
    int32_t moon = srp >= 0 ? srp : _rplBufferPtr ? 0 : s_highlights >= 0 ? s_highlights : Moon_Active();
    if (moon && !swos_data_exists(MOON_PITCH_FILE)) {
        fprintf(stderr, "[moon] a match on the moon, but MOON is not installed: shown on grass\n");
        moon = 0;
    }
    s_shown = moon;
    if (moon != Moon_Active())
        fprintf(stderr, "[moon] this match is shown on %s\n", moon ? "the moon it was played on" : "its own grass");
    graphics_follows(moon);
}

void Moon_PlaybackEnd(void)
{
    s_shown = -1;
    graphics_follows(Moon_Active());
}

/* The menus' music again when MOON is chosen or left (not at the start: nothing plays yet). */
static void music_follows(void)
{
    static int32_t s_was = -1;
    extern uint16_t _menuMusic;
    extern void StopMusic(void);
    extern void TryPlayMusic(void);
    const int32_t now = Moon_MenuMusic() != NULL;
    if (s_was >= 0 && now != s_was && _menuMusic) {
        fprintf(stderr, "[moon] the menus' music again: %s\n", now ? "MOON's" : "the player's");
        StopMusic();
        TryPlayMusic();
    }
    s_was = now;
}

/* MOON's look and physics: the menus' blues (above), the backdrop's (menu_backgrounds.c), and the
 * menu music (above), and the match's physics: MOON's while MOON is played -- the moon's gravity, the Amiga's game
 * (dos_gameplay.c GAMEPLAY_MOON) -- whatever OPTIONS -> GAMEPLAY says, which no longer offers it;
 * the player's style again when another world is chosen. Borrowed, as the online lobby borrows the
 * host's: SWOS.ini keeps the player's. After every install of the world and its mods (frontend.c
 * at the start, world_switch.c install_all). */
void Moon_ApplyStyle(void)
{
    extern void MenuBackgrounds_Refresh(void);
    extern void DosMenus_AmigaWhile(int on);
    DosMenus_AmigaWhile(Moon_Active());   /* (the Amiga's menus first: the backdrop then MOON's blues) */
    menu_colours(Moon_Active());
    graphics_follows(Moon_Active());
    MenuBackgrounds_Refresh();          /* (the backdrop: MOON's blues, or back) */
    music_follows();
    venus_leagues(Moon_Active());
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
