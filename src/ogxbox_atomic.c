/*
 * ogxbox_atomic.c -- SDL's atomics and spin locks for the original Xbox (SWOS United, 2026-12-13),
 * in place of nxdk's (libSDL2's SDL_atomic.obj and SDL_spinlock.obj are then not linked).
 *
 * nxdk builds SDL without the compiler's atomics: each SDL_Atomic... takes one of 32 spin locks,
 * and a spin lock that is taken waits with Sleep(0), which lets only threads of the same or a
 * higher priority run. The sound thread runs above the game's: when it wanted a lock the game
 * had been stopped inside of, it waited for ever and nothing below it ran again -- the picture
 * stood still and the sound was gone, every thread ready to run. (The third of its kind after
 * malloc's, third_party/pdclib_ogxbox.)
 *
 * The processor does these in one instruction, so there is no lock to wait for. SDL's own spin
 * locks (its timers) are left: those wait with a real sleep, so that the holder goes on.
 */
#ifdef SWOS_OGXBOX_BUILD

#include <SDL.h>
#include <windows.h>

SDL_bool SDL_AtomicCAS(SDL_atomic_t *a, int oldval, int newval)
{
    return __sync_bool_compare_and_swap(&a->value, oldval, newval) ? SDL_TRUE : SDL_FALSE;
}

SDL_bool SDL_AtomicCASPtr(void **a, void *oldval, void *newval)
{
    return __sync_bool_compare_and_swap(a, oldval, newval) ? SDL_TRUE : SDL_FALSE;
}

int   SDL_AtomicSet(SDL_atomic_t *a, int v)     { return __atomic_exchange_n(&a->value, v, __ATOMIC_SEQ_CST); }
void *SDL_AtomicSetPtr(void **a, void *v)       { return __atomic_exchange_n(a, v, __ATOMIC_SEQ_CST); }
int   SDL_AtomicAdd(SDL_atomic_t *a, int v)     { return __atomic_fetch_add(&a->value, v, __ATOMIC_SEQ_CST); }
int   SDL_AtomicGet(SDL_atomic_t *a)            { return __atomic_load_n(&a->value, __ATOMIC_SEQ_CST); }
void *SDL_AtomicGetPtr(void **a)                { return __atomic_load_n(a, __ATOMIC_SEQ_CST); }

void SDL_MemoryBarrierReleaseFunction(void)     { __sync_synchronize(); }
void SDL_MemoryBarrierAcquireFunction(void)     { __sync_synchronize(); }

SDL_bool SDL_AtomicTryLock(SDL_SpinLock *lock)
{
    return __atomic_exchange_n(lock, 1, __ATOMIC_ACQUIRE) == 0 ? SDL_TRUE : SDL_FALSE;
}

/* (one processor: while the lock is taken its holder is not running, turning round gains nothing) */
void SDL_AtomicLock(SDL_SpinLock *lock)
{
    while (!SDL_AtomicTryLock(lock))
        Sleep(1);
}

void SDL_AtomicUnlock(SDL_SpinLock *lock)
{
    __atomic_store_n(lock, 0, __ATOMIC_RELEASE);
}

#else
typedef int ogxbox_atomic_unused;
#endif
