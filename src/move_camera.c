/*
 * Amiga SWOS RE Project
 * SWOS Amiga C/68000 Reversed by Ben Baker (https://github.com/benbaker76)
 * SWOS DOS Reversed by Zlatko Karakaš (https://github.com/zlatkok)
 */
#include "long_bench.h"
#include "camera.h"
#include "game_types.h"
#include "display.h"
#include "dos_mode.h"   /* _gDosGameplay: SIM_CAM_AIM_* */

/* cameraX / cameraY are FixedPoint unions (see game_types.h).
 *   cameraX.raw     = full 32-bit 16.16 fixed-point value
 *   cameraX.s.i     = integer part (high word; same storage on both LE and BE)
 *   cameraX.s.frac  = fractional part (low word)
 * MoveCamera accumulates via .raw; position consumers use .s.i. */
extern FixedPoint _cameraX;
extern FixedPoint _cameraY;
extern uint16_t _cameraCoordinatesValid;

/* ---- External globals ---- */
extern uint16_t _showFansCounter;
extern Sprite   _ballSprite;
extern uint16_t _whichCard;
extern Sprite  *_bookedPlayer;
extern uint16_t _playingPenalties;
extern uint16_t _waitForPlayerToGoInTimer;
extern uint16_t _leavingSubsMenu;
extern uint16_t _inSubstitutesMenu;
extern Sprite   _goal1TopSprite;
extern Sprite   _goal2BottomSprite;
extern uint16_t _substituteInProgress;
extern uint16_t _benchXLimit;
extern uint16_t _gameStatePl;
extern uint16_t _gameState;
extern TeamGeneralInfo *_lastTeamPlayedBeforeBreak;
extern int16_t  _cameraDirection;
extern uint16_t _trainingGame;
extern int16_t  _penaltiesState;
extern uint16_t _cameraXVelocity;
extern uint16_t _cameraYVelocity;

/* ---- External functions ---- */
extern void SetCameraCoordinates(int16_t targetX, int16_t targetY);

/* ---- Data tables (moved from asm inline data) ---- */

/* nextCameraDirections: given direction 0..7, provides x/y sign pairs.
 * Each entry is two int32_t (x_sign, y_sign) — 8 pairs total.
 * Values: -1, 0, or 1. */
static const int32_t nextCameraDirections[16] = {
    0, -1,  1, -1,  1, 0,  1, 1,
    0, 1,  -1, 1,  -1, 0,  -1, -1
};

/* Maximum camera movement per frame in 16.16 fixed-point = 5.0 pixels */
#define MAX_CAMERA_MOVEMENT  0x00050000L

/* ================================================================
 * MoveCamera  (SWOS2.s line 9625)
 *
 * Per-frame camera tracking. Priority order:
 * 1. showFansCounter active → do nothing
 * 2. Booking → lock on booked player
 * 3. Penalties → lock on penalty spot (336, 107)
 * 4. Substitution timers → lock on bench area
 * 5. Subs menu open → goal/bench state logic
 * 6. Normal game → velocity-based ball tracking
 * 7. Set pieces → narrowed bounds
 * 8. Special states → fixed camera targets
 *
 * Uses 16.16 fixed-point for smooth sub-pixel movement.
 * SetCameraCoordinates handles the integer position update.
 * ================================================================ */
__attribute__((used, externally_visible))
/* ------------------------------------------------------------------
 * The Xbox 360 game's picture (GAMEPLAY_XBLA).
 *
 * That game draws through a camera of its renderer (class at vtable 0x82015B90), and
 * a sprite is `onScreen` when it falls in THAT camera's picture: 1024 x 512 screen
 * pixels at 2.25 x 2, so 455.1 x 256 of the pitch. MoveCamera hands it the point to
 * look at -- the target plus the lead, before any clamp of the classic camera
 * (0x821986F8 -> 0x82190D20 -> SetTarget 0x82158970) -- and the camera closes three
 * times the frame's time of the remaining distance each frame (0x82158B38, the time
 * capped at 0.02 s). The original takes the real time of the frame; here it is a
 * sixtieth, always, so that both ends of a match and a replay see the same picture.
 *
 * 16.16, the top left corner of the picture in pitch pixels: [0], [1] where it is,
 * [2], [3] where it is going. [4]: 1, the next target is taken at once (the camera's
 * state when it is made); 2 then 3, all but, a frame on (after the replay of a goal);
 * 4 then 5, the whole way (that replay cut short). [5]: the frame replayed a goal,
 * for the next frame to take up (game_loop.c).
 * ------------------------------------------------------------------ */
int32_t _xblaView[6] = { 0, 0, 0, 0, 1, 0 };

#define XBLA_VIEW_W   ((int32_t)(((int64_t)1024 << 16) * 4 / 9))    /* 1024 / 2.25 */
#define XBLA_VIEW_H   ((int32_t)256 << 16)

static void xblaViewSetTarget(int16_t x, int16_t y);
void XblaPictureCam_Reset(void);

/* A match begins: the picture stands where the classic camera does, at the top of the
 * pitch's middle (336, 16), and moves from there once the teams are out. */
void XblaView_Reset(void)
{
    XblaPictureCam_Reset();
    _xblaView[5] = 0;
    _xblaView[4] = 1;
    xblaViewSetTarget(336, 16);
}

/* After the replay of a goal the picture has all but arrived at the next target when
 * the match goes on: 96 % of the way, measured (the camera keeps moving through the
 * fade, about fifty steps of its largest, 6 %). A replay cut short with the fire
 * button leaves it there altogether. */
void XblaView_Snap(int whole)
{
    _xblaView[4] = whole ? 4 : 2;
}

static void xblaViewSetTarget(int16_t x, int16_t y)
{
    int32_t tx = (int32_t)x * 65536 - XBLA_VIEW_W / 2;
    int32_t ty = (int32_t)y * 65536 - XBLA_VIEW_H / 2;
    if (tx < 0) tx = 0;
    if (tx + XBLA_VIEW_W > ((int32_t)672 << 16)) tx = ((int32_t)672 << 16) - XBLA_VIEW_W;
    if (ty < 0) ty = 0;
    if (ty + XBLA_VIEW_H > ((int32_t)880 << 16)) ty = ((int32_t)880 << 16) - XBLA_VIEW_H;
    if (_xblaView[4] == 1) {
        _xblaView[0] = tx;
        _xblaView[1] = ty;
        _xblaView[4] = 0;
    } else if (_xblaView[4] == 2 || _xblaView[4] == 4) {
        _xblaView[4]++;         /* the frame itself is still tested against the old picture */
    }
    _xblaView[2] = tx;
    _xblaView[3] = ty;
}

/* One frame of the camera: a twentieth (3 x 1/60) of the way to the target. It moves
 * after the frame is drawn, so the sprites of a frame are tested against the picture
 * the frame before left: the step comes first in a frame, the new target after it. */
void XblaView_Step(void)
{
    int32_t dx = _xblaView[2] - _xblaView[0], dy = _xblaView[3] - _xblaView[1];
    if (_xblaView[4] == 3 || _xblaView[4] == 5) {
        int32_t rest = _xblaView[4] == 3 ? 25 : 0;
        _xblaView[0] += dx - (rest ? dx / rest : 0);
        _xblaView[1] += dy - (rest ? dy / rest : 0);
        _xblaView[4] = 0;
        return;
    }
    _xblaView[0] += dx / 20;
    _xblaView[1] += dy / 20;
}

/* Is a sprite at (x, y - z), w wide and h high, in that picture? (0x821561B8: the
 * sprite's own x and y, no hot spot taken off.) */
int XblaView_OnScreen(int16_t x, int16_t y, int16_t w, int16_t h)
{
    int32_t dx = (int32_t)x * 65536 - _xblaView[0];
    int32_t dy = (int32_t)y * 65536 - _xblaView[1];
    return dx < XBLA_VIEW_W && dx > -((int32_t)w * 65536) &&
           dy < XBLA_VIEW_H && dy > -((int32_t)h * 65536);
}

/* ------------------------------------------------------------------
 * The picture's own camera in the Xbox 360 style.
 *
 * That style's match runs on a 320x256 camera with that game's margins, and its
 * `onScreen` on the renderer's soft camera above; neither is pleasant to look through
 * on our screen. So the PICTURE is given a camera of its own: this routine's tail once
 * more with the Amiga style's numbers -- a 336x272 view, margins 63 and 37 -- on the
 * same target and lead, with a position of its own. Nothing in the match's play reads it
 * (camera.c draws from it).
 * ------------------------------------------------------------------ */
/* [0], [1]: 16.16, the picture's corner as the Amiga style's camera. [2]: it has one (0
 * before its first step and through a replay: then it stands where the match's does).
 * [3], [4]: where the match's camera stood at the last step. Match state all the same
 * (sim_state.c): the clock's and the names' sprites are placed by the picture and the
 * replay ring records it, and both are state -- a frame played again from a loaded
 * state has to find this camera where it was. */
int32_t _xblaPicture[5];
#define g_xblaPictureCam   _xblaPicture
#define s_pictureCamValid  _xblaPicture[2]
#define s_pictureSimX      _xblaPicture[3]
#define s_pictureSimY      _xblaPicture[4]

/* The match's camera was put somewhere (a kick-off, a replay's end): the picture's goes
 * with it, the two views' middles together. */
static void xblaPictureCamSnap(void)
{
    int32_t x = (int32_t)_cameraX.s.i + 160 - 168, y = (int32_t)_cameraY.s.i + 128 - 136;
    /* (the Amiga style's camera never leaves 16..592: the pitch's first and last rows of
     *  tiles are not for showing) */
    if (x < 0) x = 0; else if (x > 336) x = 336;
    if (y < 16) y = 16; else if (y > 592) y = 592;
    g_xblaPictureCam[0] = x * 65536;
    g_xblaPictureCam[1] = y * 65536;
    s_pictureCamValid = 1;
}

/* For the picture (camera.c): the camera's corner, 16.16. Before its first step -- the
 * teams coming out, when MoveCamera does nothing -- and through a replay, which places
 * the match's camera itself, it stands where that one does. */
int32_t XblaPictureCam_Corner(int axis, int placed)
{
    if (!s_pictureCamValid || placed) {
        xblaPictureCamSnap();
        s_pictureCamValid = 0;      /* (and takes up from the match's again at its next step) */
    }
    return g_xblaPictureCam[axis];
}

void XblaPictureCam_Reset(void)
{
    s_pictureCamValid = 0;
}

static void xblaPictureCamStep(int16_t targetX, int16_t targetY, int16_t margin, int pictureCase)
{
    int16_t camX, camY, dx, dy, simDx, simDy;
    int32_t fx = 0, fy = 0, nx, ny;

    /* (the match's camera moves five pixels a frame, some twenty when it parks at the final
     *  whistle: more than that is a placement) */
    simDx = (int16_t)(_cameraX.s.i - (int16_t)s_pictureSimX);
    simDy = (int16_t)(_cameraY.s.i - (int16_t)s_pictureSimY);
    s_pictureSimX = _cameraX.s.i;
    s_pictureSimY = _cameraY.s.i;
    if (!s_pictureCamValid ||
        ((simDx > 40 || simDx < -40 || simDy > 40 || simDy < -40) &&
         /* (not for the result: that game puts its camera there at a stroke, the Amiga
          *  style's walks, and the picture is the Amiga's) */
         _gameState != ST_RESULT_ON_HALFTIME && _gameState != ST_RESULT_AFTER_THE_GAME)) {
        xblaPictureCamSnap();
        return;
    }

    /* The margin: the Amiga style's own, as its routine has it. In open play, at set pieces
     * and cards that is the Xbox 360 game's translated (48 -> 63, 24 -> 37, none stays). At
     * the bench the two games' rules part, and the picture has the Amiga's: 51 while a man
     * walks on; with the substitutes' menu up 37, and once this camera stands at the
     * bench's height (303..323 for 272 lines) 51 while a substitute is on his way and none
     * otherwise. (The Amiga asks first whether a goal is in view there, which at that
     * height none can be: they lie above 303 and below 595.) */
    if (pictureCase == 1)
        margin = 51;
    else if (pictureCase == 2) {
        const int16_t y = (int16_t)(g_xblaPictureCam[1] >> 16);
        margin = y >= 303 && y <= 323 ? (_substituteInProgress != 0 ? 51 : 0) : 37;
    } else
        margin = margin == 48 ? 63 : margin == 24 ? 37 : margin;
    targetX = (int16_t)(targetX - 168 + (int16_t)_cameraXVelocity);
    targetY = (int16_t)(targetY - 136 + (int16_t)_cameraYVelocity);
    if (336 - margin <= margin) targetX = 168;
    else {
        if (targetX < margin) targetX = margin;
        if (targetX >= 336 - margin) targetX = (int16_t)(336 - margin);
    }
    if (_trainingGame != 0) {
        if (targetY <= 0x50) targetY = 0x50;
        if (targetY >= 544) targetY = 544;
    } else {
        if (targetY <= 0x10) targetY = 0x10;
        if (targetY >= 592) targetY = 592;
    }

    camX = (int16_t)(g_xblaPictureCam[0] >> 16);
    camY = (int16_t)(g_xblaPictureCam[1] >> 16);
    dx = (int16_t)(targetX - camX);
    dy = (int16_t)(targetY - camY);
    if (dx == 0 && dy == 0)
        return;
    if (dx != 0) fx = (int32_t)0x4000 * (int32_t)(int16_t)(dx >> 2);
    if (dy != 0) fy = (int32_t)0x4000 * (int32_t)(int16_t)(dy >> 2);
    if (fx >= MAX_CAMERA_MOVEMENT) fx = MAX_CAMERA_MOVEMENT;
    if (fx <= -MAX_CAMERA_MOVEMENT) fx = -MAX_CAMERA_MOVEMENT;
    if (fy >= MAX_CAMERA_MOVEMENT) fy = MAX_CAMERA_MOVEMENT;
    if (fy <= -MAX_CAMERA_MOVEMENT) fy = -MAX_CAMERA_MOVEMENT;
    nx = g_xblaPictureCam[0] + fx;
    ny = g_xblaPictureCam[1] + fy;
    if (nx < 0) nx = (int32_t)(uint16_t)nx;                                    /* whole part 0 */
    if ((nx >> 16) >= 336) nx = ((int32_t)336 << 16) | (nx & 0xFFFF);
    if ((ny >> 16) < 0x10) ny = ((int32_t)0x10 << 16) | (ny & 0xFFFF);
    if ((ny >> 16) >= 608) ny = ((int32_t)608 << 16) | (ny & 0xFFFF);
    g_xblaPictureCam[0] = nx;
    g_xblaPictureCam[1] = ny;
}

void MoveCamera(void)
{
    int16_t boundsMargin;    /* d1 — controls how tight the camera clamp is */
    int16_t targetX;         /* d3 — camera target X */
    int16_t targetY;         /* d4 — camera target Y */
    int32_t ballDeltaX;      /* d3 in velocity path — 32-bit */
    int32_t ballDeltaY;      /* d4 in velocity path — 32-bit */
    /* The Xbox 360 game's routine (0x821982D0) is this one with the margins of its
     * 320-wide view: 48 in open play, 24 at set pieces, cards and the bench. */
    const int xbla = _gGameplayStyle == GAMEPLAY_XBLA;
    const int16_t marginWide = xbla ? 48 : 63, marginNarrow = xbla ? 24 : 37;
    /* For the picture's camera in the Xbox 360 style (xblaPictureCamStep): which of the
     * Amiga style's own margin rules the frame falls under where that game's differ --
     * 0 none (its margin, translated), 1 the bench (51), 2 the substitutes' menu. */
    int pictureCase = 0;

    if (_showFansCounter != 0)
        return;

    /* Default: load ball sprite deltas for velocity path */
    ballDeltaX = _ballSprite.deltaX.raw;
    ballDeltaY = _ballSprite.deltaY.raw;

    /* ---- Priority 1: Booking ---- */
    if (_whichCard != 0) {
        Sprite *bookedSpr = _bookedPlayer;
        targetX = bookedSpr->x.s.i;
        targetY = bookedSpr->y.s.i;
        _cameraXVelocity = 0;
        _cameraYVelocity = 0;
        boundsMargin = marginNarrow;
        goto offset_and_clamp_to_view;
    }

    /* ---- Priority 2: Penalties ---- */
    if (_playingPenalties != 0) {
        targetX = 336;
        targetY = 107;
        _cameraXVelocity = 0;
        _cameraYVelocity = 0;
        boundsMargin = 0;
        goto offset_and_clamp_to_view;
    }

    /* ---- Priority 3: Substitution timers ---- */
    if (_waitForPlayerToGoInTimer != 0)
        goto bench_camera_mode;

    if (_leavingSubsMenu != 0) {
        boundsMargin = marginNarrow;
        targetX = 211;
        targetY = 449;
        _cameraXVelocity = 0;
        _cameraYVelocity = 0;
        goto offset_and_clamp_to_view;
    }

    /* ---- Priority 4: Substitutes menu open ---- */
    if (_inSubstitutesMenu != 0) {
        boundsMargin = marginNarrow;
        if (xbla) {
            /* No test of where the camera stands: a goal in view keeps the margin,
             * else it is 48 while a substitute walks and none otherwise. */
            pictureCase = 2;
            if ((_goal1TopSprite.imageIndex != (int16_t)0xFFFF && _goal1TopSprite.onScreen != 0) ||
                (_goal2BottomSprite.imageIndex != (int16_t)0xFFFF && _goal2BottomSprite.onScreen != 0))
                goto bench_camera_target_and_zero_vel;
            boundsMargin = _substituteInProgress != 0 ? 48 : 0;
            pictureCase = 2;
            goto bench_camera_target_and_zero_vel;
        }
        {
            int16_t camY = (int16_t)(_cameraY.raw >> 16);
            if (camY >= SIM_CAMERA_BENCH_Y_LO && camY <= SIM_CAMERA_BENCH_Y_HI) {
                /* The camera has reached the bench view (the asm's literal
                 * 303..323 — see SIM_CAMERA_BENCH_Y_*, which is f(view) and
                 * reproduces the DOS release's own 339..359 at 200 lines). */
                boundsMargin = 37;

                /* Check if goal1TopSprite is visible */
                if (_goal1TopSprite.imageIndex != (int16_t)0xFFFF) {
                    if (_goal1TopSprite.onScreen != 0)
                        goto bench_camera_target_and_zero_vel;
                }

                /* Check if goal2BottomSprite is visible */
                if (_goal2BottomSprite.imageIndex != (int16_t)0xFFFF) {
                    if (_goal2BottomSprite.onScreen != 0)
                        goto bench_camera_target_and_zero_vel;
                }

                /* Check if substitute is in progress */
                if (_substituteInProgress != 0)
                    goto bench_camera_mode;

                boundsMargin = 0;
                goto bench_camera_target_and_zero_vel;
            }
        }
        goto bench_camera_target_and_zero_vel;
    }

    /* ---- Priority 5: Pre-play camera direction ---- */
    if (_gameStatePl != ST_GAME_IN_PROGRESS) {
        TeamGeneralInfo *teamPtr = _lastTeamPlayedBeforeBreak;
        if (teamPtr != (TeamGeneralInfo *)0) {
            Sprite *spritePtr = teamPtr->controlledPlayer;
            if (spritePtr != (Sprite *)0) {
                int16_t dir = spritePtr->direction;
                /* Look up camera direction vector from table */
                ballDeltaX = nextCameraDirections[dir * 2];
                ballDeltaY = nextCameraDirections[dir * 2 + 1];
                goto apply_accel_limits_setup;
            }
        }
        /* Fallback: use global cameraDirection */
        if (_cameraDirection >= 0) {
            int16_t dir = _cameraDirection;
            ballDeltaX = nextCameraDirections[dir * 2];
            ballDeltaY = nextCameraDirections[dir * 2 + 1];
        } else {
            ballDeltaX = 0;
            ballDeltaY = 0;
        }
    }

    /* ---- Velocity update: accelerate toward ball movement direction ---- */
apply_accel_limits_setup:
    {
        int16_t accel = 2;       /* d0 */
        int16_t maxXVel = 40;    /* d1 = $28 */
        int16_t maxYVel = 40;    /* d2 = $28 */

        /* Update X velocity */
        if (ballDeltaX != 0) {
            if (ballDeltaX > 0) {
                /* Ball moving right → accelerate X positive */
                if ((int16_t)_cameraXVelocity != maxXVel)
                    _cameraXVelocity += accel;
            } else {
                /* Ball moving left → accelerate X negative */
                if ((int16_t)_cameraXVelocity != -maxXVel)
                    _cameraXVelocity -= accel;
            }
        }

        /* Update Y velocity */
        if (ballDeltaY != 0) {
            if (ballDeltaY > 0) {
                /* Ball moving down → accelerate Y positive */
                if ((int16_t)_cameraYVelocity != maxYVel)
                    _cameraYVelocity += accel;
            } else {
                /* Ball moving up → accelerate Y negative */
                if ((int16_t)_cameraYVelocity != -maxYVel)
                    _cameraYVelocity -= accel;
            }
        }

        /* ---- Bounds margin selection ---- */
        boundsMargin = marginWide;   /* d1 = $3F, default */

        if (_gameStatePl == ST_GAME_IN_PROGRESS)
            goto state_based_camera_target;

        boundsMargin = marginWide;   /* redundant but matches asm */

        /* Narrow bounds for set pieces (corners and throw-ins) */
        if (_gameState == ST_CORNER_LEFT || _gameState == ST_CORNER_RIGHT)
            goto narrow_bounds_for_set_pieces;
        if (_gameState >= ST_THROW_IN_FORWARD_RIGHT && _gameState <= ST_THROW_IN_BACK_LEFT)
            goto narrow_bounds_for_set_pieces;

        goto state_based_camera_target;
    }

narrow_bounds_for_set_pieces:
    boundsMargin = marginNarrow;   /* d1 = $25 */

state_based_camera_target:
    /* Check for special game states that use fixed camera targets */
    if (_gameState >= ST_STARTING_GAME && _gameState <= ST_GAME_ENDED) {
        if (_gameState == ST_STARTING_GAME)
            goto tunnel_halftime_camera_target;
        if (_gameState == ST_CAMERA_GOING_TO_SHOWERS)
            goto tunnel_halftime_camera_target;
        if (_gameState == ST_FIRST_HALF_ENDED)
            goto target_ball_position;
        if (_gameState == ST_GAME_ENDED) {
            if (_penaltiesState < 0)
                goto center_camera_fulltime;
            goto target_ball_position;
        }
        if (_gameState == ST_GOING_TO_HALFTIME)
            goto tunnel_halftime_camera_target;
        if (_gameState == ST_PLAYERS_GOING_TO_SHOWER)
            goto tunnel_halftime_camera_target;
        if (_gameState == ST_RESULT_AFTER_THE_GAME)
            goto results_screen_camera_target;

        /* Other states in ST_STARTING_GAME..ST_GAME_ENDED range */
center_camera_fulltime:
        targetX = 0x150;
        targetY = 0x1C1;
        _cameraXVelocity = 0;
        _cameraYVelocity = 0;
        goto offset_and_clamp_to_view;
    }

target_ball_position:
    /* Use ball's integer position */
    targetX = _ballSprite.x.s.i;
    targetY = _ballSprite.y.s.i;
    goto offset_and_clamp_to_view;

results_screen_camera_target:
    targetX = 0x150;
    targetY = 0x81;
    _cameraXVelocity = 0;
    _cameraYVelocity = 0;
    goto offset_and_clamp_to_view;

tunnel_halftime_camera_target:
    targetX = 0x24E;
    targetY = 0x1C1;
    _cameraXVelocity = 0;
    _cameraYVelocity = 0;
    goto offset_and_clamp_to_view;

bench_camera_mode:
    boundsMargin = xbla ? 48 : 0x33;    /* 51 */
    pictureCase = 1;
    goto bench_camera_target_and_zero_vel;

bench_camera_target_and_zero_vel:
    targetX = (int16_t)_benchXLimit;
    targetY = 0x1C1;
    _cameraXVelocity = 0;
    _cameraYVelocity = 0;
    /* fall through to offset_and_clamp_to_view */

offset_and_clamp_to_view:
    /* Center the view: subtract half screen dimensions */
    /* Centre the view on the target. Both halves come from the SIMULATION view
     * (display.h), not the render width: 168/136 at the port's own 336x272,
     * 160/100 at the DOS release's 320x200.
     *
     * DOS MODE AIMS WITH THE DOS VIEW. MoveCamera itself is the same routine in both
     * releases -- same branches, same easing (delta >> 2, times 0x4000, 16.16), and the
     * same cap (swos.asm's `maxCameraMovement dd 50000h` is our MAX_CAMERA_MOVEMENT) --
     * so there is no separate DOS algorithm to port. What differs is the view every
     * constant is derived from, and the half-view above is the one that decides where the
     * camera AIMS: the ball is held 100 lines from the top in DOS and 136 in this port,
     * so the camera sits lower, starts moving at a different moment and reaches its
     * limits at different times. That is the movement difference, and it is this line.
     *
     * The CLAMPS below deliberately keep using _sim_view_*, which is the geometry we
     * actually draw: a 272-line render driven by the DOS Y clamp (664) would scroll 56
     * lines past the bottom of the 880-tall pitch. So the camera moves like DOS and stops
     * where this port can still draw -- position differs at the edges, by design. */
    if (xbla) {
        xblaViewSetTarget((int16_t)(targetX + (int16_t)_cameraXVelocity),
                          (int16_t)(targetY + (int16_t)_cameraYVelocity));
        xblaPictureCamStep(targetX, targetY, boundsMargin, pictureCase);
    }
    targetX -= (SIM_CAM_AIM_WIDTH / 2);
    targetY -= (int16_t)(SIM_CAM_AIM_HEIGHT / 2);

    /* Apply camera velocity */
    targetX += (int16_t)_cameraXVelocity;
    targetY += (int16_t)_cameraYVelocity;

    /* Clamp X so the _screen_width-wide view stays on the pitch. */
    {
        /* pitchWidth(0x2A0=672) - viewWidth = how far the camera may pan and keep the
         * view on the pitch (=0x150 at 336). On wide/ultrawide displays the view nears
         * the pitch width and this range collapses or inverts — then just center the
         * view on the pitch (the whole pitch is visible; the camera can't pan). */
        int16_t panRange = SIM_CAMERA_PAN_RANGE;
        int16_t xMax = panRange - boundsMargin;
        if (xMax <= boundsMargin) {
            targetX = (int16_t)(panRange / 2);
        } else {
            if (targetX < boundsMargin)
                targetX = boundsMargin;
            if (targetX >= xMax)
                targetX = xMax;
        }
    }

    /* Clamp Y based on game mode */
    if (_trainingGame != 0) {
        if (targetY <= 0x50)
            targetY = 0x50;
        if (targetY >= SIM_CAMERA_MAX_Y_TRN)   /* 0x220 = 544 at 272 lines */
            targetY = SIM_CAMERA_MAX_Y_TRN;
    } else {
        if (targetY <= 0x10)
            targetY = 0x10;
        if (targetY >= SIM_CAMERA_MAX_Y)       /* 0x250 = 592 at 272 lines */
            targetY = SIM_CAMERA_MAX_Y;
    }

    /* ---- Compute fixed-point delta from current camera position ---- */
    {
        int16_t cameraIntX = (int16_t)(_cameraX.raw >> 16);
        int16_t cameraIntY = (int16_t)(_cameraY.raw >> 16);
        int16_t dx = targetX - cameraIntX;
        int16_t dy = targetY - cameraIntY;

        if (dx == 0 && dy == 0)
            return;   /* No movement needed */

        /* Scale delta to 16.16 fixed-point */
        int32_t fixedDx = 0;
        if (dx != 0) {
            int16_t scaledDx = dx >> 2;   /* asr.w #2 */
            fixedDx = (int32_t)0x4000 * (int32_t)scaledDx;
        }

        int32_t fixedDy = 0;
        if (dy != 0) {
            int16_t scaledDy = dy >> 2;   /* asr.w #2 */
            fixedDy = (int32_t)0x4000 * (int32_t)scaledDy;
        }

        /* Clamp to ±MAX_CAMERA_MOVEMENT */
        if (fixedDx >= MAX_CAMERA_MOVEMENT)
            fixedDx = MAX_CAMERA_MOVEMENT;
        if (fixedDx <= -MAX_CAMERA_MOVEMENT)
            fixedDx = -MAX_CAMERA_MOVEMENT;
        if (fixedDy >= MAX_CAMERA_MOVEMENT)
            fixedDy = MAX_CAMERA_MOVEMENT;
        if (fixedDy <= -MAX_CAMERA_MOVEMENT)
            fixedDy = -MAX_CAMERA_MOVEMENT;

        /* Add to current fixed-point camera position */
        int32_t newXFixed = fixedDx + _cameraX.raw;
        int32_t newYFixed = fixedDy + _cameraY.raw;
        if (xbla) {
            /* That game keeps the fraction in a word of its own and adds it signed:
             * a fraction of a half or more counts as below the whole pixel. */
            newXFixed = fixedDx + (int32_t)((uint32_t)(uint16_t)cameraIntX << 16) + (int16_t)_cameraX.s.frac;
            newYFixed = fixedDy + (int32_t)((uint32_t)(uint16_t)cameraIntY << 16) + (int16_t)_cameraY.s.frac;
        }

        /* Write fractional part only (low 16 bits of fixed-point result).
         * On big-endian 68k, cameraX.raw high word = integer, low word = fraction.
         * We update only the fraction here; SetCameraCoordinates handles integer. */
        /* Keep only the fractional half (low 16 bits) for accumulation.
         * The integer part gets written by SetCameraCoordinates below.
         * With FixedPoint union this is a direct field write — on BE it
         * targets the low word of the uint32, on LE it targets the low
         * two bytes of the struct, both of which ARE the frac field. */
        _cameraX.s.frac = (uint16_t)newXFixed;
        _cameraY.s.frac = (uint16_t)newYFixed;

        /* Extract integer part (swap d1/d2 in asm) */
        int16_t newIntX = (int16_t)(newXFixed >> 16);
        int16_t newIntY = (int16_t)(newYFixed >> 16);

        /* Final clamp of integer position */
        if (newIntX < 0)
            newIntX = 0;
        if (newIntX >= SIM_CAMERA_PAN_RANGE)   /* pitchWidth - viewWidth */
            newIntX = SIM_CAMERA_PAN_RANGE;

        if (newIntY < 0x10)
            newIntY = 0x10;
        if (newIntY >= SIM_CAMERA_POS_MAX_Y)   /* 0x260 = 880 - 272 lines */
            newIntY = SIM_CAMERA_POS_MAX_Y;

        SetCameraCoordinates(newIntX, newIntY);
        _cameraCoordinatesValid = 0;
    }
}
