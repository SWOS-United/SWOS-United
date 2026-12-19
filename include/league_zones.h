/*
 * league_zones.h -- a career's league tables in their zones' colours (src/league_zones.c; the SWOS 96/97
 * Mod's tools/zones.py, Davide Lorigliola, MIT): each row's background tells where the club ends the
 * season -- light blue (0Dh) the best way up (Champions League, promotion), green (0Eh) the second
 * (Europa League, a play-off), dark blue (08h) the Conference League, orange (0Ch) a play-out, gray (02h)
 * relegation -- a computer club's name in its row's colour (the human club's keeps its own), and a legend
 * of the colours used under the title.
 *
 * The zones are bin/data_json/zones/<world tag>.json (scripts/world_zones.py, from the Mod's DATA\ZONEN5.DAT),
 * per league (comp id) and division; a top flight of a league-phase world takes its European places from
 * its association's UEFA rank and the 2026/27 access list (UefaCoef_AssociationRank,
 * UefaAccess_PlaceColours) as the Mod's. Shown the whole season, from the first match day (Playa,
 * 2026-12-04; it was from mid-season), for the career's league and, in the season loop, every other
 * league of the world. SDL builds (JSON).
 */
#ifndef LEAGUE_ZONES_H
#define LEAGUE_ZONES_H

#include <stdint.h>

/* The table being drawn (DIYLeagueTournament16BeforeDraw, each group): 1 when it has zones to show --
 * a league table of a world career with them, any match day. `mostPlayed`, `perGroup`: unused now
 * (it was from mid-season). */
int32_t  LeagueZones_Begin(uint16_t mostPlayed, uint16_t perGroup);
/* Place 1..'s zone colour, 0 the game's own (after LeagueZones_Begin gave 1); `first` the row of the
 * table its group begins at. A B team that may not go up has no colour for going up, and the clubs
 * below it stand a place higher for it, as the season's end passes it over. */
uint16_t LeagueZones_RowColour(int32_t place, int32_t first);
/* The legend: up to 6 boxes, each its colour and label (after LeagueZones_Begin gave 1). */
int32_t  LeagueZones_Legend(uint16_t *colour, const char **label, int32_t max);
/* A world career's league table marks the human club by an arrow, not a colour (Playa, 2026-12-03):
 * 1 when the table being drawn does -- its name cell then coloured as any club's. */
int32_t  LeagueZones_MarkOwn(void);
/* The arrow (SWOS 2020's yellow rightArrow, the menus2020 mod's pixmaps) left of the human club's
 * place number, menu entry `numberEntry`; nothing without the pictures. */
void     LeagueZones_OwnArrow(int32_t numberEntry);

#endif
