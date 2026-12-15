/*
 * united_update.h -- the game brings itself up to date (src/united_update.c; docs/UPDATES.md).
 * Native SDL builds with HTTPS whose project names a server (PROJECT_UPDATE_URL), and only a
 * copy that came with its list of files (update.json beside the program: the installer's).
 * Elsewhere every call does nothing.
 */
#ifndef UNITED_UPDATE_H
#define UNITED_UPDATE_H

#include <stdint.h>

/* At start, once the settings are read: the copy's own list read, an update left half done
 * noted, else the server asked in the background. `quiet`: a test's run (a rig) -- nothing. */
void    Update_Start(int32_t quiet);

/* Before the first menu: an update the program before this one downloaded is put in place, its
 * progress shown. 1: done, and the game is starting again (the caller quits); 0 nothing to do,
 * or it failed (said) and the game goes on. */
int32_t Update_FinishPending(void);

/* Every menu frame: on the main menu, once a run, a newer version is offered. */
void    Update_MenuFrame(void);

/* How the start's check stands (the world data's waits for it: src/world_fetch.c): -1 this copy does
 * not update itself, 0 still asking, 1 no newer version, 2 a newer version is there. */
int32_t Update_CheckState(void);

#endif /* UNITED_UPDATE_H */
