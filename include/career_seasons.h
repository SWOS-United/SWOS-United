/*
 * career_seasons.h -- the team databases 96/97's world can be played with (src/career_seasons.c):
 * ORIGINAL (what SWOS itself shipped; index 0 is 96/97's own, the game's data), SEASON (the
 * community's, seasons/ beside the game) and DLC (a team database the DLC Manager put in the
 * player's mods folder). OPTIONS -> WORLD's list and SEASON START choose among them
 * (src/world_menu.c). SDL builds.
 */
#ifndef CAREER_SEASONS_H
#define CAREER_SEASONS_H

#include "swos_types.h"

enum { CAREER_SEASON_ORIGINAL, CAREER_SEASON_SEASON, CAREER_SEASON_DLC, CAREER_SEASON_GROUPS };

int32_t     CareerSeasons_Count(void);
const char *CareerSeasons_Label(int32_t i);      /* as the lists show it: "V0.9", "2008/09" */
const char *CareerSeasons_LongLabel(int32_t i);  /* for lists with room: "SWOS V0.9" (mod.json "season_long") */
const char *CareerSeasons_Title(int32_t i);      /* with its years: "1994/95 V0.9" */
const char *CareerSeasons_Slug(int32_t i);       /* its folder's name ("" for 96/97's own) */
const char *CareerSeasons_Sort(int32_t i);
int32_t     CareerSeasons_Group(int32_t i);
const char *CareerSeasons_Dir(int32_t i);        /* its folder ("" for 96/97's own: the game's data) */
int32_t     CareerSeasons_IndexOf(const char *slug);   /* 0 (96/97's own) when unknown */
int32_t     CareerSeasons_Running(void);         /* the one played (0 in another world) */
const char *CareerSeasons_RunningSlug(void);
const char *CareerSeasons_LabelOf(const char *slug);
void        CareerSeasons_Rescan(void);

#endif /* CAREER_SEASONS_H */
