/*
 * xbla_hil.c -- the Xbox 360 game's highlights (.HIL as it saves them) played as a replay.
 *
 * Its .HIL keeps the DOS header (3626 bytes, but big-endian, the teams in the Amiga's 1018-byte
 * layout) and scenes of 120000 bytes: the game's whole replay ring, 10000 records of 12 bytes,
 * one frame record per pass of its 60 Hz match loop followed by that frame's sprites
 * (the Xbox 360 port's docs/HIL_FORMAT_XBLA.md):
 *
 *   frame  (dw0 bit 30): dw0 bits 14-17 crowd pattern, 7-13 team 1 goals, 0-6 team 2 goals;
 *                        dw1 bits 14-24 / 3-13 the camera X / Y (11-bit signed)
 *   sprite:              dw0 bit 31 HUD layer, bits 18-28 the image (DOS numbering);
 *                        dw1 bits 14-24 x, 3-13 y - z (11-bit signed, the sprite's centre)
 *   dw0 bit 29: the end of the scene
 *
 * Our scenes are 19000 bytes at 50 Hz, too small for its ~350 frames, so it does not go
 * through the highlights player: it becomes a replay held in memory -- META from the header,
 * FRMS from the scenes one after the other -- that the .SRP viewer
 * plays (replay_v2.c ReplayV2_LoadXblaHil). The same thing as a frame of its port's .XRP:
 * image = DOS number - 114, world X = x - centre X, world Y = y - z - centre Y, the centres the
 * DOS game's. The file stays as it is; we never write one.
 *
 * What its scenes do not hold, and so is not shown: the advertising boards (its player draws
 * them itself) and the minute.
 */
#include "game_types.h"
#include "endian_helpers.h"
#include "srp_writer.h"
#include "xbla_hil.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "miniz_swos.h"

#define HDR_BYTES       3626
#define SCENE_BYTES     120000u
#define TEAM1_OFF       8
#define TEAM2_OFF       1028
#define TEAM_BYTES      1018
#define NAME_OFF        3416
#define ROUND_OFF       3516
#define SCENES_OFF      3616
#define GOALS1_OFF      3618
#define GOALS2_OFF      3620
#define PITCH_OFF       3622
#define MAXSUBS_OFF     3624
#define DOS_TO_AMIGA    114
#define MAX_SPRITES     78
#define META_LEN        (2 + 2 + 2 + 2 + 4 + 32 + 2 + 2 + 2 + 2 + 2 + 40 + 40 + 2 * TEAM_BYTES)

/* The DOS game's sprite centres (x, y) from image 341 on: the same as the Xbox 360 game's
 * (checked against a match it recorded both ways). */
#define XBLA_HIL_CENTRES_FIRST 341
static const int8_t s_centres[][2] = {
    {4, 12}, {5, 12}, {3, 12}, {4, 12}, {3, 12}, {5, 12}, {2, 12}, {4, 12},
    {3, 12}, {2, 12}, {3, 12}, {3, 12}, {2, 12}, {1, 12}, {3, 12}, {2, 12},
    {2, 12}, {3, 12}, {3, 12}, {1, 12}, {2, 12}, {3, 12}, {2, 12}, {2, 12},
    {4, 12}, {4, 12}, {4, 12}, {4, 12}, {4, 12}, {4, 12}, {3, 16}, {3, 17},
    {3, 13}, {3, 16}, {3, 17}, {3, 12}, {3, 15}, {2, 16}, {2, 12}, {1, 15},
    {2, 16}, {4, 12}, {1, 15}, {2, 16}, {4, 12}, {3, 15}, {2, 16}, {1, 12},
    {1, 15}, {2, 16}, {4, 12}, {3, 15}, {2, 16}, {1, 12}, {4, 3}, {4, 10},
    {3, 8}, {8, 8}, {3, 7}, {6, 7}, {4, 3}, {7, 3}, {4, 13}, {4, 0},
    {13, 5}, {0, 5}, {10, 1}, {2, 1}, {11, 9}, {1, 9}, {0, 8}, {0, 8},
    {10, 8}, {11, 8}, {3, 12}, {3, 11}, {4, 13}, {4, 13}, {4, 13}, {0, 13},
    {0, 13}, {4, 13}, {0, 13}, {4, 13}, {4, 13}, {4, 13}, {4, 13}, {0, 13},
    {0, 13}, {4, 13}, {0, 13}, {4, 13}, {3, 13}, {3, 13}, {8, 14}, {0, 14},
    {1, 14}, {7, 14}, {1, 14}, {7, 14}, {2, 15}, {4, 12}, {5, 12}, {3, 12},
    {4, 12}, {3, 12}, {5, 12}, {2, 12}, {4, 12}, {3, 12}, {2, 12}, {3, 12},
    {3, 12}, {2, 12}, {1, 12}, {3, 12}, {2, 12}, {2, 12}, {3, 12}, {3, 12},
    {1, 12}, {2, 12}, {3, 12}, {2, 12}, {2, 12}, {4, 12}, {4, 12}, {4, 12},
    {4, 12}, {4, 12}, {4, 12}, {3, 16}, {3, 17}, {3, 13}, {3, 16}, {3, 17},
    {3, 12}, {3, 15}, {2, 16}, {2, 12}, {1, 15}, {2, 16}, {4, 12}, {1, 15},
    {2, 16}, {4, 12}, {3, 15}, {2, 16}, {1, 12}, {1, 15}, {2, 16}, {4, 12},
    {3, 15}, {2, 16}, {1, 12}, {4, 3}, {4, 10}, {3, 8}, {8, 8}, {3, 7},
    {6, 7}, {4, 3}, {7, 3}, {4, 13}, {4, 0}, {13, 5}, {0, 5}, {10, 1},
    {2, 1}, {11, 9}, {1, 9}, {0, 8}, {0, 8}, {10, 8}, {11, 8}, {3, 12},
    {3, 11}, {4, 13}, {4, 13}, {4, 13}, {0, 13}, {0, 13}, {4, 13}, {0, 13},
    {4, 13}, {4, 13}, {4, 13}, {4, 13}, {0, 13}, {0, 13}, {4, 13}, {0, 13},
    {4, 13}, {3, 13}, {3, 13}, {8, 14}, {0, 14}, {1, 14}, {7, 14}, {1, 14},
    {7, 14}, {2, 15}, {4, 12}, {5, 12}, {3, 12}, {4, 12}, {3, 12}, {5, 12},
    {2, 12}, {4, 12}, {3, 12}, {2, 12}, {3, 12}, {3, 12}, {2, 12}, {1, 12},
    {3, 12}, {2, 12}, {2, 12}, {3, 12}, {3, 12}, {1, 12}, {2, 12}, {3, 12},
    {2, 12}, {2, 12}, {4, 12}, {4, 12}, {4, 12}, {4, 12}, {4, 12}, {4, 12},
    {3, 16}, {3, 17}, {3, 13}, {3, 16}, {3, 17}, {3, 12}, {3, 15}, {2, 16},
    {2, 12}, {1, 15}, {2, 16}, {4, 12}, {1, 15}, {2, 16}, {4, 12}, {3, 15},
    {2, 16}, {1, 12}, {1, 15}, {2, 16}, {4, 12}, {3, 15}, {2, 16}, {1, 12},
    {4, 3}, {4, 10}, {3, 8}, {8, 8}, {3, 7}, {6, 7}, {4, 3}, {7, 3},
    {4, 13}, {4, 0}, {13, 5}, {0, 5}, {10, 1}, {2, 1}, {11, 9}, {1, 9},
    {0, 8}, {0, 8}, {10, 8}, {11, 8}, {3, 12}, {3, 11}, {4, 13}, {4, 13},
    {4, 13}, {0, 13}, {0, 13}, {4, 13}, {0, 13}, {4, 13}, {4, 13}, {4, 13},
    {4, 13}, {0, 13}, {0, 13}, {4, 13}, {0, 13}, {4, 13}, {3, 13}, {3, 13},
    {8, 14}, {0, 14}, {1, 14}, {7, 14}, {1, 14}, {7, 14}, {2, 15}, {4, 12},
    {5, 12}, {3, 12}, {4, 12}, {3, 12}, {5, 12}, {2, 12}, {4, 12}, {3, 12},
    {2, 12}, {3, 12}, {3, 12}, {2, 12}, {1, 12}, {3, 12}, {2, 12}, {2, 12},
    {3, 12}, {3, 12}, {1, 12}, {2, 12}, {3, 12}, {2, 12}, {2, 12}, {4, 12},
    {4, 12}, {4, 12}, {4, 12}, {4, 12}, {4, 12}, {3, 16}, {3, 17}, {3, 13},
    {3, 16}, {3, 17}, {3, 12}, {3, 15}, {2, 16}, {2, 12}, {1, 15}, {2, 16},
    {4, 12}, {1, 15}, {2, 16}, {4, 12}, {3, 15}, {2, 16}, {1, 12}, {1, 15},
    {2, 16}, {4, 12}, {3, 15}, {2, 16}, {1, 12}, {4, 3}, {4, 10}, {3, 8},
    {8, 8}, {3, 7}, {6, 7}, {4, 3}, {7, 3}, {4, 13}, {4, 0}, {13, 5},
    {0, 5}, {10, 1}, {2, 1}, {11, 9}, {1, 9}, {0, 8}, {0, 8}, {10, 8},
    {11, 8}, {3, 12}, {3, 11}, {4, 13}, {4, 13}, {4, 13}, {0, 13}, {0, 13},
    {4, 13}, {0, 13}, {4, 13}, {4, 13}, {4, 13}, {4, 13}, {0, 13}, {0, 13},
    {4, 13}, {0, 13}, {4, 13}, {3, 13}, {3, 13}, {8, 14}, {0, 14}, {1, 14},
    {7, 14}, {1, 14}, {7, 14}, {2, 15}, {4, 12}, {5, 12}, {3, 12}, {4, 12},
    {3, 12}, {5, 12}, {2, 12}, {4, 12}, {3, 12}, {2, 12}, {3, 12}, {3, 12},
    {2, 12}, {1, 12}, {3, 12}, {2, 12}, {2, 12}, {3, 12}, {3, 12}, {1, 12},
    {2, 12}, {3, 12}, {2, 12}, {2, 12}, {4, 12}, {4, 12}, {4, 12}, {4, 12},
    {4, 12}, {4, 12}, {3, 16}, {3, 17}, {3, 13}, {3, 16}, {3, 17}, {3, 12},
    {3, 15}, {2, 16}, {2, 12}, {1, 15}, {2, 16}, {4, 12}, {1, 15}, {2, 16},
    {4, 12}, {3, 15}, {2, 16}, {1, 12}, {1, 15}, {2, 16}, {4, 12}, {3, 15},
    {2, 16}, {1, 12}, {4, 3}, {4, 10}, {3, 8}, {8, 8}, {3, 7}, {6, 7},
    {4, 3}, {7, 3}, {4, 13}, {4, 0}, {13, 5}, {0, 5}, {10, 1}, {2, 1},
    {11, 9}, {1, 9}, {0, 8}, {0, 8}, {10, 8}, {11, 8}, {3, 12}, {3, 11},
    {4, 13}, {4, 13}, {4, 13}, {0, 13}, {0, 13}, {4, 13}, {0, 13}, {4, 13},
    {4, 13}, {4, 13}, {4, 13}, {0, 13}, {0, 13}, {4, 13}, {0, 13}, {4, 13},
    {3, 13}, {3, 13}, {8, 14}, {0, 14}, {1, 14}, {7, 14}, {1, 14}, {7, 14},
    {2, 15}, {4, 12}, {5, 12}, {3, 12}, {4, 12}, {3, 12}, {5, 12}, {2, 12},
    {4, 12}, {3, 12}, {2, 12}, {3, 12}, {3, 12}, {2, 12}, {1, 12}, {3, 12},
    {2, 12}, {2, 12}, {3, 12}, {3, 12}, {1, 12}, {2, 12}, {3, 12}, {2, 12},
    {2, 12}, {4, 12}, {4, 12}, {4, 12}, {4, 12}, {4, 12}, {4, 12}, {3, 16},
    {3, 17}, {3, 13}, {3, 16}, {3, 17}, {3, 12}, {3, 15}, {2, 16}, {2, 12},
    {1, 15}, {2, 16}, {4, 12}, {1, 15}, {2, 16}, {4, 12}, {3, 15}, {2, 16},
    {1, 12}, {1, 15}, {2, 16}, {4, 12}, {3, 15}, {2, 16}, {1, 12}, {4, 3},
    {4, 10}, {3, 8}, {8, 8}, {3, 7}, {6, 7}, {4, 3}, {7, 3}, {4, 13},
    {4, 0}, {13, 5}, {0, 5}, {10, 1}, {2, 1}, {11, 9}, {1, 9}, {0, 8},
    {0, 8}, {10, 8}, {11, 8}, {3, 12}, {3, 11}, {4, 13}, {4, 13}, {4, 13},
    {0, 13}, {0, 13}, {4, 13}, {0, 13}, {4, 13}, {4, 13}, {4, 13}, {4, 13},
    {0, 13}, {0, 13}, {4, 13}, {0, 13}, {4, 13}, {3, 13}, {3, 13}, {8, 14},
    {0, 14}, {1, 14}, {7, 14}, {1, 14}, {7, 14}, {2, 15}, {4, 12}, {5, 12},
    {3, 12}, {4, 12}, {3, 12}, {5, 12}, {2, 12}, {4, 12}, {3, 12}, {2, 12},
    {3, 12}, {3, 12}, {2, 12}, {1, 12}, {3, 12}, {2, 12}, {2, 12}, {3, 12},
    {3, 12}, {1, 12}, {2, 12}, {3, 12}, {2, 12}, {2, 12}, {5, 13}, {10, 16},
    {12, 14}, {12, 12}, {13, 8}, {13, 7}, {8, 8}, {-2, 7}, {0, 8}, {1, 12},
    {1, 14}, {1, 16}, {4, 13}, {2, 7}, {5, 13}, {10, 16}, {12, 14}, {12, 12},
    {13, 8}, {13, 7}, {8, 8}, {-2, 7}, {0, 8}, {1, 12}, {1, 14}, {1, 16},
    {4, 13}, {2, 7}, {4, 14}, {4, 15}, {3, 17}, {4, 14}, {4, 15}, {3, 17},
    {4, 12}, {5, 12}, {3, 12}, {4, 12}, {3, 12}, {5, 12}, {2, 12}, {4, 12},
    {3, 12}, {2, 12}, {3, 12}, {3, 12}, {2, 12}, {1, 12}, {3, 12}, {2, 12},
    {2, 12}, {3, 12}, {3, 12}, {1, 12}, {2, 12}, {3, 12}, {2, 12}, {2, 12},
    {5, 13}, {10, 16}, {12, 14}, {12, 12}, {13, 8}, {13, 7}, {8, 8}, {-2, 7},
    {0, 8}, {1, 12}, {1, 14}, {1, 16}, {4, 13}, {2, 7}, {5, 13}, {10, 16},
    {12, 14}, {12, 12}, {13, 8}, {13, 7}, {8, 8}, {-2, 7}, {0, 8}, {1, 12},
    {1, 14}, {1, 16}, {4, 13}, {2, 7}, {4, 14}, {4, 15}, {3, 17}, {4, 14},
    {4, 15}, {3, 17}, {4, 12}, {5, 12}, {3, 12}, {4, 12}, {3, 12}, {5, 12},
    {2, 12}, {4, 12}, {3, 12}, {2, 12}, {3, 12}, {3, 12}, {2, 12}, {1, 12},
    {3, 12}, {2, 12}, {2, 12}, {3, 12}, {3, 12}, {1, 12}, {2, 12}, {3, 12},
    {2, 12}, {2, 12}, {5, 13}, {10, 16}, {12, 14}, {12, 12}, {13, 8}, {13, 7},
    {8, 8}, {-2, 7}, {0, 8}, {1, 12}, {1, 14}, {1, 16}, {4, 13}, {2, 7},
    {5, 13}, {10, 16}, {12, 14}, {12, 12}, {13, 8}, {13, 7}, {8, 8}, {-2, 7},
    {0, 8}, {1, 12}, {1, 14}, {1, 16}, {4, 13}, {2, 7}, {4, 14}, {4, 15},
    {3, 17}, {4, 14}, {4, 15}, {3, 17}, {4, 12}, {5, 12}, {3, 12}, {4, 12},
    {3, 12}, {5, 12}, {2, 12}, {4, 12}, {3, 12}, {2, 12}, {3, 12}, {3, 12},
    {2, 12}, {1, 12}, {3, 12}, {2, 12}, {2, 12}, {3, 12}, {3, 12}, {1, 12},
    {2, 12}, {3, 12}, {2, 12}, {2, 12}, {5, 13}, {10, 16}, {12, 14}, {12, 12},
    {13, 8}, {13, 7}, {8, 8}, {-2, 7}, {0, 8}, {1, 12}, {1, 14}, {1, 16},
    {4, 13}, {2, 7}, {5, 13}, {10, 16}, {12, 14}, {12, 12}, {13, 8}, {13, 7},
    {8, 8}, {-2, 7}, {0, 8}, {1, 12}, {1, 14}, {1, 16}, {4, 13}, {2, 7},
    {4, 14}, {4, 15}, {3, 17}, {4, 14}, {4, 15}, {3, 17}, {1, 3}, {1, 3},
    {1, 3}, {1, 3}, {1, 3}, {6, 8}, {6, 8}, {6, 8}, {6, 8}, {1, 2},
    {1, 2}, {1, 2}, {1, 2}, {1, 2}, {1, 2}, {1, 2}, {1, 2}, {1, 2},
    {2, 2}, {1, 2}, {2, 2}, {2, 2}, {2, 2}, {2, 2}, {2, 2}, {2, 2},
    {0, 23}, {0, 27}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0},
    {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0},
    {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0},
    {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0},
    {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0},
    {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0},
    {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0},
    {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0},
    {0, 0}, {0, 0}, {0, 0}, {0, 0}, {4, 12}, {5, 12}, {3, 12}, {4, 12},
    {3, 12}, {5, 12}, {2, 12}, {2, 13}, {5, 13}, {4, 12}, {4, 12}, {0, 0},
    {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {2, 3}, {2, 3},
    {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {-8, 0}, {-8, 0},
    {-8, 0}, {-8, 0}, {0, 0}, {0, 0}, {0, 0}, {-8, 0}, {-8, 0}, {-8, 0},
    {-8, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {-8, 0},
    {-8, 0}, {-8, 0}, {-8, 0}, {-8, 0}, {-8, 0}, {0, 0}, {0, 0}, {0, 0},
    {0, 0}, {0, 0}, {0, 0}, {-8, 0}, {-8, 0}, {-8, 0}, {-8, 0}, {-8, 0},
    {-8, 0},
};

static int16_t sext11(uint32_t v)
{
    return (int16_t)((int32_t)((v & 0x7FFu) ^ 0x400u) - 0x400);
}

int32_t XblaHil_Is(const uint8_t *file, uint32_t len)
{
    uint32_t n;
    if (!file || len < HDR_BYTES || BE_READ_U32(file) != 8)
        return 0;
    n = BE_READ_U16(file + SCENES_OFF);
    return n >= 1 && n <= 10 && BE_READ_U32(file + 4) == HDR_BYTES + 10 * SCENE_BYTES &&
           len >= HDR_BYTES + n * SCENE_BYTES;
}

typedef struct {
    uint8_t *p;
    uint32_t len, cap;
} Buf;

static int put(Buf *b, const void *src, uint32_t n)
{
    if (b->len + n > b->cap) {
        uint32_t cap = b->cap ? b->cap : 65536;
        uint8_t *q;
        while (cap < b->len + n)
            cap *= 2;
        if (!(q = (uint8_t *)realloc(b->p, cap)))
            return 0;
        b->p = q;
        b->cap = cap;
    }
    memcpy(b->p + b->len, src, n);
    b->len += n;
    return 1;
}

uint8_t *XblaHil_ToReplay(const uint8_t *hil, uint32_t len, uint32_t *outLen)
{
    Buf frms = { 0 };
    uint8_t meta[META_LEN], head[FRAME_HEAD_BYTES], *frame = NULL, *file;
    uint32_t scenes, s, frames = 0, total, crc, off;
    struct { uint32_t fourcc; const uint8_t *body; uint32_t len; } chunks[2];
    int ok = 1, i;

    if (!XblaHil_Is(hil, len))
        return NULL;
    scenes = BE_READ_U16(hil + SCENES_OFF);
    frame = (uint8_t *)malloc(FRAME_HEAD_BYTES + MAX_SPRITES * SPRITE_BYTES);
    if (!frame)
        return NULL;

    for (s = 0; s < scenes && ok; s++) {
        const uint8_t *r = hil + HDR_BYTES + s * SCENE_BYTES, *end = r + SCENE_BYTES;
        uint32_t sprites = 0, open = 0;
        for (; ok; r += 12) {
            uint32_t d0 = r < end ? BE_READ_U32(r) : 0x20000000u, d1;
            if ((d0 & 0x60000000u) && open) {   /* the next frame or the end: this one is done */
                BE_WRITE_U16(frame, (uint16_t)sprites);
                ok = put(&frms, frame, FRAME_HEAD_BYTES + sprites * SPRITE_BYTES);
                frames++;
                open = 0;
            }
            if (d0 & 0x20000000u)
                break;
            d1 = BE_READ_U32(r + 4);
            if (d0 & 0x40000000u) {
                memset(frame, 0, FRAME_HEAD_BYTES);
                BE_WRITE_U32(frame + 2, (uint32_t)(int32_t)sext11(d1 >> 14) << 16);
                BE_WRITE_U32(frame + 6, (uint32_t)(int32_t)sext11(d1 >> 3) << 16);
                BE_WRITE_U16(frame + 10, (uint16_t)((d0 >> 7) & 0x7F));
                BE_WRITE_U16(frame + 12, (uint16_t)(d0 & 0x7F));
                BE_WRITE_U16(frame + 14, (uint16_t)((d0 >> 14) & 0xF));
                sprites = 0;
                open = 1;
            } else if (open && !(d0 & 0x80000000u) && sprites < MAX_SPRITES) {
                int32_t dos = (int32_t)((d0 >> 18) & 0x7FF), k = dos - XBLA_HIL_CENTRES_FIRST;
                int32_t cx = 0, cy = 0;
                uint8_t *p = frame + FRAME_HEAD_BYTES + sprites * SPRITE_BYTES;
                if (dos < DOS_TO_AMIGA)
                    continue;
                if (k >= 0 && k < (int32_t)(sizeof s_centres / sizeof s_centres[0])) {
                    cx = s_centres[k][0];
                    cy = s_centres[k][1];
                }
                BE_WRITE_U16(p, (uint16_t)(dos - DOS_TO_AMIGA));
                BE_WRITE_U16(p + 2, (uint16_t)(sext11(d1 >> 14) - cx));
                BE_WRITE_U16(p + 4, (uint16_t)(sext11(d1 >> 3) - cy));
                sprites++;
            }
        }
    }
    free(frame);
    if (!ok || frames == 0) {
        free(frms.p);
        return NULL;
    }

    /* META: as its port's .XRP writes it, from the header */
    memset(meta, 0, sizeof meta);
    off = 0;
    BE_WRITE_U16(meta + off, 1);                    off += 2;  /* version */
    BE_WRITE_U16(meta + off, 320);                  off += 2;  /* screen width */
    BE_WRITE_U16(meta + off, 16 | 32 | 256);        off += 2;  /* the view recorded; XBLA style */
    BE_WRITE_U16(meta + off, 256);                  off += 2;  /* view height */
    BE_WRITE_U32(meta + off, (uint32_t)time(NULL)); off += 4;
    memcpy(meta + off, "SWOS XBLA highlights", 20); off += 32;
    BE_WRITE_U16(meta + off, BE_READ_U16(hil + GOALS1_OFF)); off += 2;
    BE_WRITE_U16(meta + off, BE_READ_U16(hil + GOALS2_OFF)); off += 2;
    BE_WRITE_U16(meta + off, BE_READ_U16(hil + PITCH_OFF));  off += 2;
    BE_WRITE_U16(meta + off, BE_READ_U16(hil + MAXSUBS_OFF)); off += 2;
    off += 2;
    memcpy(meta + off, hil + NAME_OFF, 40);         off += 40;
    memcpy(meta + off, hil + ROUND_OFF, 40);        off += 40;
    memcpy(meta + off, hil + TEAM1_OFF, TEAM_BYTES); off += TEAM_BYTES;
    memcpy(meta + off, hil + TEAM2_OFF, TEAM_BYTES);

    chunks[0].fourcc = CHUNK_META; chunks[0].body = meta;   chunks[0].len = META_LEN;
    chunks[1].fourcc = CHUNK_FRMS; chunks[1].body = frms.p; chunks[1].len = frms.len;
    total = SWRP_HEADER_BYTES + 2 * SWRP_DIR_BYTES;
    for (i = 0; i < 2; i++)
        total += chunks[i].len;
    file = (uint8_t *)calloc(1, total);
    if (file) {
        memcpy(file, "SWXR", 4);
        BE_WRITE_U16(file + 4, SWRP_VERSION);
        BE_WRITE_U16(file + 6, 0);
        BE_WRITE_U16(file + 8, 60);
        BE_WRITE_U32(file + 16, frames);
        BE_WRITE_U16(file + 20, 2);
        off = SWRP_HEADER_BYTES + 2 * SWRP_DIR_BYTES;
        for (i = 0; i < 2; i++) {                   /* stored, not deflated: only in memory */
            uint8_t *d = file + SWRP_HEADER_BYTES + i * SWRP_DIR_BYTES;
            BE_WRITE_U32(d, chunks[i].fourcc);
            BE_WRITE_U32(d + 4, off);
            BE_WRITE_U32(d + 8, chunks[i].len);
            BE_WRITE_U32(d + 12, chunks[i].len);
            memcpy(file + off, chunks[i].body, chunks[i].len);
            off += chunks[i].len;
        }
        crc = (uint32_t)mz_crc32(MZ_CRC32_INIT, file + SWRP_HEADER_BYTES, total - SWRP_HEADER_BYTES);
        BE_WRITE_U32(file + 24, crc);
        *outLen = total;
    }
    free(frms.p);
    return file;
}
