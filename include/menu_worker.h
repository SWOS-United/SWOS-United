/*
 * menu_worker.h -- a menu's request to the site, on a thread of its own where there are threads.
 *
 * The web build has none (SDL_CreateThread gives NULL): there the work is done at once, in
 * MenuWorker_Start -- Https_Request lets the page go on meanwhile, the menu stands still for the
 * request's few tenths of a second -- and what comes back stands for a thread that is finished.
 * So for short jobs of the menus only: never for one that runs on, nor in a match.
 *
 * The callers keep their own "done" flag and look at it as before.
 */
#ifndef MENU_WORKER_H
#define MENU_WORKER_H

#include <SDL.h>

#ifdef __EMSCRIPTEN__

static inline SDL_Thread *MenuWorker_Start(SDL_ThreadFunction fn, const char *name, void *data)
{
    static char finished;               /* (its address: no thread, but not NULL) */
    (void)name;
    fn(data);
    return (SDL_Thread *)(void *)&finished;
}
static inline void MenuWorker_Wait(SDL_Thread *t)   { (void)t; }
static inline void MenuWorker_Detach(SDL_Thread *t) { (void)t; }

#else

/* (macros: on Windows SDL_CreateThread is one, with the C library's own thread start) */
#define MenuWorker_Start(fn, name, data) SDL_CreateThread(fn, name, data)
#define MenuWorker_Wait(t)               SDL_WaitThread(t, NULL)
#define MenuWorker_Detach(t)             SDL_DetachThread(t)

#endif

#endif /* MENU_WORKER_H */
