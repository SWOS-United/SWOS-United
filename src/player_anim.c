/*
 * Amiga SWOS RE Project
 * SWOS Amiga C/68000 Reversed by Ben Baker (https://github.com/benbaker76)
 * SWOS DOS Reversed by Zlatko Karakaš (https://github.com/zlatkok)
 */
#include "dos_mode.h"
#include "player_anim.h"
#include "game_types.h"
#include "sprites.h"     /* Sprite_AnimVisible — animation follows the RENDER view */

/* Player states */
/* PL_NORMAL defined in game_types.h */

/* Game states */
/* ST_GAME_IN_PROGRESS defined in game_types.h */

/* ---- External globals ---- */
extern Sprite **_team1SpritesTable;
extern Sprite **_team2SpritesTable;
extern uint16_t          _goalScored;
extern uint16_t          _lastTeamScoredNumber;
extern Sprite           *_lastPlayerScored;
extern uint16_t          _currentGameTick;
extern uint16_t          _gameStatePl;
extern uint16_t          _breakCameraMode;
extern AnimTable         _playerNormalStandingAnimTable;
extern uint16_t          _panicReasonCode;

/* ---- External C functions ---- */
extern void PanicHaltLoop(void);

/* ================================================================
 * setNextPlayerFrame  (SWOS2.s line 9561)
 *
 * Advances animation frame for a player sprite. Handles animation
 * command words (loop, hold, relative jump, delay change) and
 * goal celebration overlay (+24 frame offset).
 * ================================================================ */
static void setNextPlayerFrame(Sprite *s)
{
    /* Not `onScreen`: that is the SIMULATION view and is deliberately pinned to
     * the port's own 336-wide geometry so the window size cannot change CPU
     * player selection. Animation has to follow what is DRAWN, or a sprite in
     * the widescreen margin moves (movePlayer below still moves it) without its
     * frame advancing — it slides. See Sprite_AnimVisible in sprites.c; under
     * the replay rig the two are identical. */
    /* XBLA: the Xbox 360 game animates every player, on screen or not -- its recording
     * counts the timer down for men still walking on far outside the picture. */
    if (_gGameplayStyle != GAMEPLAY_XBLA && s->onScreen == 0 && !Sprite_AnimVisible(s))
        return;

    s->cycleFramesTimer -= 1;
    if (s->cycleFramesTimer != 0)
        return;

    s->frameIndex += 1;
    s->cycleFramesTimer = s->frameDelay;

    int16_t *frameTable = s->frameIndicesTable;

    for (;;) {
        int16_t idx = s->frameIndex;
        int16_t frameWord = frameTable[idx];

        if (frameWord >= 0) {
            /* Normal picture index */
            int16_t picIdx = frameWord;
            s->frameSwitchCounter = (int16_t)((uint16_t)s->frameSwitchCounter + 1u);
            picIdx += s->frameOffset;

            /* Goal celebration check */
            if (_goalScored != 0
                && s->playerState == PL_NORMAL)
            {
                uint16_t dir = (uint16_t)s->direction;
                if (dir == 0 || dir == 4) {
                    if (_lastTeamScoredNumber == (uint16_t)s->teamNumber
                        && (uint16_t)s->playerOrdinal != 1u)
                    {
                        if (s == _lastPlayerScored) {
                            /* Scorer: celebrate when (tick & 0x7F) <= 100 */
                            if ((_currentGameTick & 0x7Fu) <= 100u) {
                                picIdx += 24;
                            }
                        } else {
                            /* Non-scorer: staggered flash */
                            uint16_t v = (uint16_t)(((uint16_t)s->playerOrdinal << 2)
                                         + _currentGameTick);
                            if ((v & 63u) <= 31u) {
                                picIdx += 24;
                            }
                        }
                    }
                }
            }

            s->imageIndex = (int16_t)(uint16_t)picIdx;
            return;
        }

        /* Animation command (negative frame word) */
        if (frameWord == (int16_t)0xFC19) {
            /* -999: reset to frame 0 */
            s->frameIndex = 0;
            continue;
        }

        if (frameWord == (int16_t)0xFF9B) {
            /* -101: step back one, hold */
            s->frameIndex -= 1;
            return;
        }

        if (frameWord <= (int16_t)0xFF9C) {
            /* <= -100: relative jump */
            s->frameIndex += (int16_t)(frameWord + 100);
            continue;
        }

        /* -99 to -1: negate = new frame delay */
        int16_t newDelay = (int16_t)(-(int16_t)frameWord);
        s->frameDelay = newDelay;
        s->cycleFramesTimer = newDelay;
        s->frameIndex += 1;
        /* continue fetching next frame word */
    }
}

/* ================================================================
 * clampAxis  (shared helper macro)
 *
 * Moves a fixed-point axis (X or Y) toward destination.
 *
 * Implemented as a macro to avoid taking the address of packed
 * FixedPoint members (which would trigger -Waddress-of-packed-member).
 * All accesses are done directly via the sprite pointer so the
 * compiler uses byte-granular packed reads/writes throughout.
 *
 * _pos and _delta are FixedPoint lvalue expressions (not pointers).
 * _dest is the int16_t destination.
 *
 * Clamp conditions (from 68k cmp.w + blt/ble):
 *   negative delta (left/up): clamp when curInt <= dest
 *   positive delta (right/down): clamp when curInt >= dest
 * ================================================================ */
#define clampAxis(_pos, _delta, _dest)                  \
    do {                                                 \
        int32_t _dv = (_delta).raw;                      \
        if (_dv != 0) {                                  \
            (_pos).raw += _dv;                           \
            int16_t _cur = (_pos).s.i;                   \
            int16_t _dst = (_dest);                      \
            if (_dv < 0) {                               \
                if (_cur <= _dst) {                      \
                    (_pos).s.i  = _dst;                  \
                    (_delta).raw = 0;                    \
                }                                        \
            } else {                                     \
                if (_cur >= _dst) {                      \
                    (_pos).s.i  = _dst;                  \
                    (_delta).raw = 0;                    \
                }                                        \
            }                                            \
        }                                                \
    } while (0)

/* ================================================================
 * movePlayer  (SWOS2.s line 9645)
 *
 * Moves player X/Y toward destination using fixed-point deltas.
 * Clamps to destination when passed. When stopped and PL_NORMAL,
 * switches to standing animation table.
 * ================================================================ */
static void movePlayer(Sprite *s)
{
    if (s->onScreen == 0 && !Sprite_AnimVisible(s)) {
        /* Off-screen: only move when game in progress, no anim switch */
        if (_gameStatePl == ST_GAME_IN_PROGRESS) {
            clampAxis(s->x, s->deltaX, s->destX);
            clampAxis(s->y, s->deltaY, s->destY);
            return;
        }
        /* Not in progress: fall through to normal path */
    }

    /* Normal (on-screen or non-game-in-progress) path */
    clampAxis(s->x, s->deltaX, s->destX);
    clampAxis(s->y, s->deltaY, s->destY);

    /* Check if we should switch to standing animation */
    if (s->playerState != PL_NORMAL)
        return;
    if (s->deltaX.raw != 0)
        return;
    if (s->deltaY.raw != 0)
        return;

    /* Player has stopped. Check for DESTREACHEDSTATE update. */
    if (_gameStatePl != ST_GAME_IN_PROGRESS) {
        if (_breakCameraMode == 3) {
            if (s->destReachedState == 2) {
                s->destReachedState = 3;
            }
        }
    }

    /* Switch to standing anim if not already using it */
    if (s->animationTable != &_playerNormalStandingAnimTable) {
        SetPlayerAnimationTable(&_playerNormalStandingAnimTable, s);
    }
}

/* ================================================================
 * MovePlayers  (SWOS2.s line 9536)
 *
 * Iterates all 22 players (team1 + team2) and calls
 * setNextPlayerFrame + movePlayer for each.
 * ================================================================ */
__attribute__((used, externally_visible))
void MovePlayers(void)
{
    int16_t i;

    /* Team 1 sprites */
    for (i = 0; i < 11; i++) {
        Sprite *s = _team1SpritesTable[i];
        setNextPlayerFrame(s);
        movePlayer(s);
    }

    /* Team 2 sprites */
    for (i = 0; i < 11; i++) {
        Sprite *s = _team2SpritesTable[i];
        setNextPlayerFrame(s);
        movePlayer(s);
    }
}

/* ================================================================
 * computeAnimSlot  (shared helper)
 *
 * Computes the animation table slot index:
 *   slot = (teamIdx + gkAdj) * 8 + direction
 * Returns byte offset into animFrames array (slot * 4).
 * ================================================================ */
static uint16_t computeAnimSlot(Sprite *s)
{
    uint16_t slot = (uint16_t)s->teamNumber - 1u;
    if ((uint16_t)s->playerOrdinal == 1u)
        slot += 2u;
    slot = (uint16_t)((slot << 3) + (uint16_t)s->direction);
    return (uint16_t)(slot << 2);
}

/* ================================================================
 * SetPlayerAnimationTable  (SWOS2.s line 9788)
 *
 * Sets animation table and resets frame state for restart.
 * ================================================================ */
__attribute__((used, externally_visible))
void SetPlayerAnimationTable(AnimTable *animTable, Sprite *s)
{
    s->animationTable = animTable;

    uint16_t slotOffset = computeAnimSlot(s);

    s->frameDelay = animTable->frameDelay;

    int16_t *frameIndicesPtr = animTable->animFrames[slotOffset >> 2];
    s->frameIndicesTable = frameIndicesPtr;

    if (frameIndicesPtr == 0) {
        _panicReasonCode = 0x000E;
        PanicHaltLoop();
        return;
    }

    s->frameSwitchCounter = (int16_t)0xFFFF;
    s->frameIndex         = (int16_t)0xFFFF;
    s->cycleFramesTimer   = 1;
    s->startingDirection  = s->direction;
}

/* ================================================================
 * SetPlayerAnimationTableAndPictureIndex  (SWOS2.s line 9748)
 *
 * Sets animation table without resetting frame state, and
 * immediately updates imageIndex from current frame.
 * ================================================================ */
__attribute__((used, externally_visible))
void SetPlayerAnimationTableAndPictureIndex(AnimTable *animTable, Sprite *s)
{
    s->animationTable = animTable;

    uint16_t slotOffset = computeAnimSlot(s);

    s->frameDelay = animTable->frameDelay;

    int16_t *frameIndicesPtr = animTable->animFrames[slotOffset >> 2];
    s->frameIndicesTable = frameIndicesPtr;

    if (frameIndicesPtr == 0) {
        _panicReasonCode = 0x000E;
        PanicHaltLoop();
        return;
    }

    s->startingDirection = s->direction;

    /* Read current frame word and update imageIndex if non-negative */
    int16_t *frameTable = (int16_t *)frameIndicesPtr;
    int16_t frameIdx    = s->frameIndex;
    int16_t frameWord   = frameTable[frameIdx];

    if (frameWord >= 0) {
        s->imageIndex = (int16_t)(uint16_t)((uint16_t)frameWord + (uint16_t)s->frameOffset);
    }
}
