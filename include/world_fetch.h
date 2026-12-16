/*
 * world_fetch.h -- a world's data made ready from inside the game (src/world_fetch.c): its mod
 * turned on when it is only off, downloaded and installed when it is not there. SDL builds with
 * worlds.
 */
#ifndef WORLD_FETCH_H
#define WORLD_FETCH_H

#include <stdint.h>

enum {
    WORLD_FETCH_MISSING,        /* not installed */
    WORLD_FETCH_OFF,            /* its mod is in the player's mods folder, turned off */
    WORLD_FETCH_ON              /* its data is read: the mod on (or an older setup's copy in the assets) */
};

/* How the world `w` (a WorldId) stands. 96/97: always on. */
int32_t WorldFetch_State(int32_t w);

/* The world's data ready to play: 1 when it is -- already; or its mod was off and the player had it
 * turned on; or it was downloaded and installed now, the player asked first. On, and of another
 * version's data: the update is offered, once a run. 0: not, and said or declined. From a menu. */
int32_t WorldFetch_Ready(int32_t w);

/* This build can download the world's package (HTTPS, and a link for it). */
int32_t WorldFetch_CanUpdate(int32_t w);
/* The world's package downloaded and installed over the one there, with its progress shown: 1 done. */
int32_t WorldFetch_Update(int32_t w);

/* Newer data on the server (PROJECT_WORLD_DATA_LIST_URL): at start, after the settings and the world
 * are read, asked for in the background once the game's own update check has ended without a newer
 * game (`quiet`: a rig's run -- nothing); every menu frame, on the main menu, once a run, offered:
 * UPDATE NOW or LATER. Only data of this build's structure (World_DataStructure). */
void    WorldFetch_StartCheck(int32_t quiet);
void    WorldFetch_MenuFrame(void);

/* (menus.c) a world's data is read: its WORLD.ini through the mods that are on. */
int32_t World_Installed(int32_t w);

/* SWOS's own team databases (include/mods.h MODS_ORIGINALS_DIR): whether this build can download
 * them; asked, downloaded and installed into the player's folder -- 1 when they are there now. */
int32_t WorldFetch_CanOriginals(void);
int32_t WorldFetch_Originals(void);

#endif /* WORLD_FETCH_H */
