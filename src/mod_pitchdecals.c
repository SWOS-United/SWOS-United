/* mod_pitchdecals.c -- the pitchdecals mod (bin/mods/pitchdecals; static): pictures a DATA mod adds
 * to the game's own pitches -- a pitch replaced whole, things drawn on the grass, the goals' fronts
 * -- each behind one of that mod's own settings. SDL only.
 *
 * A mod can carry no code (docs/MODS.md §9), so a DLC that adds to the pitch says what in its
 * mod.json, and this mod draws it:
 *
 *   "pitch_decals": [
 *     { "setting": "training_pitch", "pitches": [6],           "image": "training_pitch.png", "replace": true },
 *     { "setting": "orange_nets",    "pitches": [1,2,3,4,5,6], "image": "goal_nets.png" },
 *     { "setting": "orange_nets",    "sprite": "goal_top",     "image": "net_top.png" },
 *     { "setting": "coaching_zones", "pitches": [1,2,3,4,5],   "image": "coaching_zones.png" } ]
 *
 *   setting   the mod's own on / off setting (its "settings"), its "default" when SWOS.ini has none
 *   pitches   the pitches it is for, 1-6 (6 the training ground); none: all of them
 *   modes     "match" (a match: each team its own bench) and / or "training" (a training game:
 *             both halves at one bench); none: both
 *   image     a PNG in the mod's folder. A pitch's: the whole pitch, 672 x 880 (the world's
 *             pixels), its alpha 0 left as it was. A sprite's: the sprite as it is drawn
 *   at        [[x, y], ...]: the image is smaller than the pitch, put with its top-left at each place
 *             (a bench, once in a training game, twice in a match)
 *   replace   the image is the whole pitch: every cell from it (then the others over it)
 *   sprite    goal_top / goal_bottom: the goals' fronts (images 1091 / 1092, the net over a ball
 *             that crossed the line), drawn in their place in the match and its replays
 *
 * Without such a mod, a match on the training ground (the practice mod's TEAM TRAINING): two
 * benches for its one (benches_work_out).
 *
 * And a sound for the training ground, in "pitch_sounds" -- the game's own or a custom one (a
 * sound is no picture), and only there: the one pitch with no crowd to hear (dos_sound.c,
 * audio.c leave it out there), so nothing plays over or instead of a crowd:
 *
 *   "pitch_sounds": [ { "setting": "birdsong", "sound": "birdsong.wav", "volume": 15 },
 *                     { "setting": "goal_cheer", "event": "goal", "sound": "cheer.wav", "volume": 60 } ]
 *
 *   sound     a WAV or an MP3 in the mod's folder, mono or stereo, played round and round through a
 *             match there as it is (an MP3's encoder silence dr_mp3 takes off itself),
 *             on the crowd's voice -- the training ground has no crowd (dos_sound.c, audio.c);
 *             volume 1-127, 100 by default; or the setting's own choice when it is a number
 *             ("choices": ["off", "10", ..., "100"]: the volume to choose)
 *   event     "goal": not looped but played once at each goal (an own goal too), on the crowd's
 *             cheering voice -- in a match and its replays (the game's sound event for it)
 *
 * In the mods' order, each entry over the ones before it. Colours: each the nearest of the PC
 * game's palette with its pitch condition "normal" -- the grass and its shades onto the
 * condition's own entries, so a frozen or a wet pitch turns it as it turns the game's -- never the
 * fans' kit entries.
 *
 * ON THE GAME'S OWN PITCHES ONLY: the PC graphics (grafs_dos), the Amiga's made from them by the
 * setup (grafs_aga/SWCPICHn.MAP: the PC palette's indices, tools/swosdata step_aga_pc) or the
 * Amiga 500's (grafs/, MATCH GRAPHICS OCS/ECS: the same layout, the same palette); not SWOS
 * 2020's graphics, not a PC data set made from SWOS 2020, not a pitch file a mod brings, not with
 * a pitch map shown (the pitchmaps mod). Drawing only, through the engine's pitch and sprite hooks:
 * the match, a replay and a netplay peer are the same with it or without.
 *
 * SWOS_PITCHDECALS_TEST=1: the entries read, the conditions and the cells built, said in the log.
 * SWOS_PITCHDECALS_ANY_PITCH=1: a goal's sound on any pitch (to test it on a recording with goals);
 * SWOS_PITCHDECALS_TEST_GOAL=<n>: a goal's sound event at a match's n-th frame.
 * SWOS_PITCHDECALS_BENCHES=1: the training ground's two benches in a training game too (testing).
 * SWOS_PITCHDECALS_DUMP=<file.png>: the whole pitch as the game draws it (every cell, the decals in),
 * in the pitch condition's colours, written once the pitch is worked out. */
#ifdef SWOS_SDL_BUILD

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assets_check.h"       /* AssetsCheck_PcFromSwos2020 */
#include "dos_mode.h"           /* _gDosGraphics, _gDosGraphicsDir */
#include "game_types.h"         /* Sprite, SpriteGraphics */
#include "jag_graphics.h"       /* JagGfx_RemapDonated */
#include "kit_palette.h"        /* KitPalette_RemapPitch */
#include "mjson.h"
#include "mod_api.h"
#include "mods.h"               /* Mods_Count, Mods_Id, Mods_Dir */
#include "moon_world.h"         /* Moon_Active: no decals on the moon, the original's benches */
#include "swos_io.h"            /* swos_data_path, swos_data_path_base */

#include "../third_party/stb_image/stb_image.h"
#include "../third_party/dr_mp3/dr_mp3.h"      /* (its implementation: music_stream.c) */
#include <SDL.h>                                /* SDL_LoadWAV */

#define SLUG "pitchdecals"

extern void DosGfx_BuildPalette(int pitchType, uint8_t *rgb888Out);
extern uint16_t _pitchNumberAndType;
extern uint16_t _trainingGame;
extern int _menu_draw_x_offset;
extern uint8_t *_s_pitchFullPtrs[];     /* (src/pitch.c: each cell's engine tile) */
extern int stbi_write_png(char const *filename, int w, int h, int comp, const void *data, int stride_in_bytes);

enum { COLS = 42, ROWS = 55, CELLS = COLS * ROWS, TILE = 16, TILE_BYTES = 256,
       PITCH_W = COLS * TILE, PITCH_H = ROWS * TILE, MAX_DECALS = 32,
       IMG_GOAL_TOP = 1091, IMG_GOAL_BOTTOM = 1092 };

typedef struct {
    char     slug[32], setting[40];
    int32_t  def;               /* the setting's default: 1 on */
    uint8_t  pitches;           /* bit n: pitch n (1-6) */
    uint8_t  modes;             /* bit 0: a match, bit 1: a training game */
    uint8_t  replace;
    uint16_t sprite;            /* 0, or IMG_GOAL_TOP / IMG_GOAL_BOTTOM */
    int32_t  w, h;
    uint8_t *idx;               /* the image as palette indices (a sprite's; a pitch's until made sparse) */
    uint8_t *mask;              /* 1 where it shows */
    /* A pitch's, sparse (make_sparse): only the cells it shows in, each a tile's indices and mask.
     * The whole pitch twice was 1.2 MB a decal -- five of them and the PNG being read ran the
     * original Xbox out of memory, and the decals were left out. */
    int16_t *slot;              /* per cell: its tile in cidx / cmask, -1 none */
    uint8_t *cidx, *cmask;      /* ncells tiles of TILE_BYTES */
    int32_t  ncells;
} Decal;
enum { MAX_AT = 8 };

typedef struct {
    char     slug[32], setting[40], path[1400];
    int32_t  def, volume;
    uint8_t  pitches;
    uint8_t  event;             /* 0 looped through the match, 1 once at a goal */
    int16_t *pcm;               /* decoded at its first match, 16-bit, its frames as the file has them */
    uint32_t frames;
    int32_t  rate, failed;
    int32_t  channels;          /* 1, or 2: left and right by turns */
} Sound;
enum { MAX_SOUNDS = 4, VOICE_AMBIENCE = 0 /* (dos_sound.c VOICE_CROWD: the training ground's is free) */,
       VOICE_EVENT = 3 /* (VOICE_REACTION, the crowd's cheers: free there too) */, EVENT_GOAL = 1 };
static Sound   s_sound[MAX_SOUNDS];
static int32_t s_sounds;
static int32_t s_soundPlaying = -1;

static Decal   s_decal[MAX_DECALS];
static int32_t s_decals;
static int32_t s_read;          /* the mods' entries read for this pitch */
static int32_t s_readForPicture;    /* ... by pitch_picture, in a menu: read again for the match */

/* This pitch: which, whether it is the game's own, and the cells built from the decals. */
static int32_t s_dosPitch;      /* pitchLoaded's number (PC graphics), 0 none */
static int32_t s_ready, s_on;   /* worked out / something to draw here */
static int32_t s_pitch;
static uint8_t s_cover[CELLS];  /* a decal (or the replacement) touches the cell */
static int32_t s_cells;         /* how many */
static uint8_t s_tile[CELLS][TILE_BYTES];
static const uint8_t *s_key[CELLS];     /* the engine's tile the cell was built over (1: built) */
static uint8_t s_useSprite[2];  /* goal_top / goal_bottom drawn here */
static int32_t s_spriteDecal[2];

static int32_t test_on(void) { return getenv("SWOS_PITCHDECALS_TEST") != NULL; }

/* ---- reading the mods' entries ---- */

static char *slurp(const char *path, int *len)
{
    FILE *f = fopen(path, "rb");
    char *buf = NULL;
    long n;
    if (!f)
        return NULL;
    if (fseek(f, 0, SEEK_END) == 0 && (n = ftell(f)) > 0 && n < (16 << 20) && fseek(f, 0, SEEK_SET) == 0 &&
        (buf = (char *)malloc((size_t)n + 1)) != NULL) {
        if (fread(buf, 1, (size_t)n, f) == (size_t)n) {
            buf[n] = '\0';
            *len = (int)n;
        } else {
            free(buf);
            buf = NULL;
        }
    }
    fclose(f);
    return buf;
}

static void free_sounds(void)
{
    for (int32_t i = 0; i < s_sounds; i++)
        free(s_sound[i].pcm);
    memset(s_sound, 0, sizeof s_sound);
    s_sounds = 0;
}

static void free_decals(void)
{
    for (int32_t i = 0; i < s_decals; i++) {
        free(s_decal[i].idx);
        free(s_decal[i].mask);
        free(s_decal[i].slot);
        free(s_decal[i].cidx);
        free(s_decal[i].cmask);
    }
    memset(s_decal, 0, sizeof s_decal);
    s_decals = 0;
}

/* The nearest palette entry to r, g, b among those that stay put in a match: not the fans' kit
 * entries (10, 11), maroon's (12, a purple kit's), the replay R's bank (0x70-0x7F, it flashes) or
 * the top block (240-255, kit_palette.c); the pitch condition's nine only for a colour that is
 * one of them exactly (the grass and its shades: they turn with a wet or frozen pitch). An exact
 * colour first, the lowest entry that has it; a duplicate the kit variants or the Jaguar tier
 * take is moved to its twin when the tile is built (cell_tile). */
static int32_t condition_entry(int32_t i)
{
    return i == 0 || i == 7 || i == 9 || (i >= 78 && i <= 81) || i == 106 || i == 107;
}

static uint8_t nearest(const uint8_t *pal, int32_t r, int32_t g, int32_t b)
{
    int32_t best = 0, bestD = 0x7FFFFFFF;
    for (int32_t i = 0; i < 256; i++) {
        if (i == 10 || i == 11 || i == 12 || (i >= 0x70 && i <= 0x7F) || i >= 240)
            continue;
        if (condition_entry(i) && (abs(pal[i * 3] - r) > 4 || abs(pal[i * 3 + 1] - g) > 4 || abs(pal[i * 3 + 2] - b) > 4))
            continue;
        const int32_t dr = pal[i * 3] - r, dg = pal[i * 3 + 1] - g, db = pal[i * 3 + 2] - b;
        const int32_t d = 2 * dr * dr + 4 * dg * dg + 3 * db * db;
        if (d < bestD) {
            bestD = d;
            best = i;
        }
    }
    return (uint8_t)best;
}

/* ---- the mods' pictures, decoded once ----
 * A pitch-sized PNG decoded takes its RGBA and stb_image's inflate buffer at once, about 5 MB in
 * one piece for 672x880 -- more than the original Xbox has left at a match in the PC's style
 * (the pitch decals came out "outofmem" there, 2026-12-04). So each picture is decoded once, at
 * start-up (init: every on mod's) or at its first use, and kept as the 16x16 cells it shows in
 * (a few hundred KB for the Component System's five); a small one whole. */
typedef struct {
    char     *path;
    int32_t   w, h;
    uint8_t  *rgba;             /* a small one whole, else NULL */
    int16_t  *slot;             /* a pitch-sized one: per cell its tile in crgba, -1 none */
    uint8_t  *crgba;            /* its cells, TILE_BYTES * 4 each */
} Picture;
enum { MAX_PICTURES = 32 };
static Picture s_pic[MAX_PICTURES];
static int32_t s_pics;

static const Picture *picture(const char *path)
{
    int w = 0, h = 0, c = 0;
    uint8_t *rgba;
    Picture *pc;
    for (int32_t i = 0; i < s_pics; i++)
        if (strcmp(s_pic[i].path, path) == 0)
            return &s_pic[i];
    if (s_pics >= MAX_PICTURES)
        return NULL;
    rgba = stbi_load(path, &w, &h, &c, 4);
    if (!rgba) {
        fprintf(stderr, "[pitchdecals] %s: %s\n", path, stbi_failure_reason());
        return NULL;
    }
    pc = &s_pic[s_pics];
    memset(pc, 0, sizeof *pc);
    pc->path = strdup(path);
    pc->w = w;
    pc->h = h;
    if (w == PITCH_W && h == PITCH_H) {
        int32_t n = 0;
        pc->slot = (int16_t *)malloc(sizeof(int16_t) * CELLS);
        if (pc->slot) {
            for (int32_t cell = 0; cell < CELLS; cell++) {
                const int32_t x0 = (cell % COLS) * TILE, y0 = (cell / COLS) * TILE;
                int32_t any = 0;
                for (int32_t y = 0; y < TILE && !any; y++)
                    for (int32_t x = 0; x < TILE && !any; x++)
                        any = rgba[((size_t)(y0 + y) * PITCH_W + x0 + x) * 4 + 3] >= 128;
                pc->slot[cell] = any ? (int16_t)n++ : (int16_t)-1;
            }
            pc->crgba = (uint8_t *)malloc((size_t)(n ? n : 1) * TILE_BYTES * 4);
        }
        if (!pc->slot || !pc->crgba) {
            free(pc->slot);
            free(pc->crgba);
            free(pc->path);
            stbi_image_free(rgba);
            fprintf(stderr, "[pitchdecals] %s: no memory for its cells\n", path);
            return NULL;
        }
        for (int32_t cell = 0; cell < CELLS; cell++) {
            const int32_t x0 = (cell % COLS) * TILE, y0 = (cell / COLS) * TILE;
            if (pc->slot[cell] < 0)
                continue;
            for (int32_t y = 0; y < TILE; y++)
                memcpy(pc->crgba + ((size_t)pc->slot[cell] * TILE_BYTES + (size_t)y * TILE) * 4,
                       rgba + ((size_t)(y0 + y) * PITCH_W + x0) * 4, TILE * 4);
        }
        stbi_image_free(rgba);
    } else
        pc->rgba = rgba;
    s_pics++;
    return pc;
}

/* A picture's pixel as the palette's index: 1 where it shows. */
static int32_t pic_index(const uint8_t *p, const uint8_t *pal, uint8_t *e, int32_t *far)
{
    if (p[3] < 128)
        return 0;
    *e = nearest(pal, p[0], p[1], p[2]);
    {
        const int32_t dr = pal[*e * 3] - p[0], dg = pal[*e * 3 + 1] - p[1], db = pal[*e * 3 + 2] - p[2];
        *far += dr * dr + dg * dg + db * db > 3 * 8 * 8;
    }
    return 1;
}

static void load_image(Decal *d, const char *dir, const char *rel, const uint8_t *pal)
{
    char path[1400];
    int32_t far = 0;
    const Picture *pc;
    snprintf(path, sizeof path, "%s/%s", dir, rel);
    if (!(pc = picture(path)))
        return;
    if (pc->slot) {             /* a pitch's: its cells straight into the decal's */
        int32_t n = 0;
        for (int32_t c = 0; c < CELLS; c++)
            n += pc->slot[c] >= 0;
        d->slot = (int16_t *)malloc(sizeof(int16_t) * CELLS);
        d->cidx = (uint8_t *)calloc((size_t)(n ? n : 1), TILE_BYTES);
        d->cmask = (uint8_t *)calloc((size_t)(n ? n : 1), TILE_BYTES);
        if (!d->slot || !d->cidx || !d->cmask) {
            free(d->slot);
            free(d->cidx);
            free(d->cmask);
            d->slot = NULL;
            d->cidx = d->cmask = NULL;
            return;
        }
        memcpy(d->slot, pc->slot, sizeof(int16_t) * CELLS);
        for (int32_t i = 0; i < n * TILE_BYTES; i++) {
            uint8_t e;
            if (pic_index(pc->crgba + (size_t)i * 4, pal, &e, &far)) {
                d->cidx[i] = e;
                d->cmask[i] = 1;
            }
        }
        d->ncells = n;
        d->w = PITCH_W;
        d->h = PITCH_H;
    } else {
        const int32_t w = pc->w, h = pc->h;
        d->idx = (uint8_t *)calloc((size_t)w * h, 1);
        d->mask = (uint8_t *)calloc((size_t)w * h, 1);
        if (!d->idx || !d->mask) {
            free(d->idx);
            free(d->mask);
            d->idx = d->mask = NULL;
            return;
        }
        for (int32_t i = 0; i < w * h; i++) {
            uint8_t e;
            if (pic_index(pc->rgba + (size_t)i * 4, pal, &e, &far)) {
                d->idx[i] = e;
                d->mask[i] = 1;
            }
        }
        d->w = w;
        d->h = h;
    }
    if (far)
        fprintf(stderr, "[pitchdecals] %s: %d pixels of a colour the palette does not have (the nearest)\n",
                path, (int)far);
}

/* init: every on mod's pictures decoded while there is memory (before the menus). */
static void decode_pictures(void)
{
    for (int32_t i = 0; i < Mods_Count(); i++) {
        char path[1400];
        int len = 0;
        char *json;
        const char *arr;
        int arrl;
        if (strcmp(Mods_Id(i), SLUG) == 0)
            continue;
        snprintf(path, sizeof path, "%s/mod.json", Mods_Dir(i));
        if (!(json = slurp(path, &len)))
            continue;
        if (mjson_find(json, len, "$.pitch_decals", &arr, &arrl) == MJSON_TOK_ARRAY) {
            int off = 0, ko, kl, vo, vl, vt;
            while ((off = mjson_next(arr, arrl, off, &ko, &kl, &vo, &vl, &vt)) != 0) {
                char image[256] = "";
                if (vt != MJSON_TOK_OBJECT ||
                    mjson_get_string(arr + vo, vl, "$.image", image, (int)sizeof image) <= 0)
                    continue;
                snprintf(path, sizeof path, "%s/%s", Mods_Dir(i), image);
                picture(path);
            }
        }
        free(json);
    }
    if (s_pics)
        fprintf(stderr, "[pitchdecals] %d pictures decoded at the start\n", (int)s_pics);
}

/* A pitch decal's pixel at the pitch's (x, y): 1 where it shows, *e its index. */
static int32_t decal_px(const Decal *d, int32_t x, int32_t y, uint8_t *e)
{
    if (d->slot) {
        const int16_t k = d->slot[(y / TILE) * COLS + x / TILE];
        if (k < 0)
            return 0;
        const size_t at = (size_t)k * TILE_BYTES + (size_t)(y % TILE) * TILE + (size_t)(x % TILE);
        if (!d->cmask[at])
            return 0;
        *e = d->cidx[at];
        return 1;
    }
    const size_t at = (size_t)y * PITCH_W + x;
    if (!d->mask[at])
        return 0;
    *e = d->idx[at];
    return 1;
}

/* A pitch decal kept as the cells it shows in (the whole pitch's twice given back). Left whole
 * when there is no memory for it. */
static void make_sparse(Decal *d)
{
    int32_t n = 0;
    int16_t *slot = (int16_t *)malloc(sizeof(int16_t) * CELLS);
    if (!slot)
        return;
    for (int32_t c = 0; c < CELLS; c++) {
        const int32_t x0 = (c % COLS) * TILE, y0 = (c / COLS) * TILE;
        int32_t any = 0;
        for (int32_t y = 0; y < TILE && !any; y++)
            for (int32_t x = 0; x < TILE && !any; x++)
                any = d->mask[(size_t)(y0 + y) * PITCH_W + x0 + x];
        slot[c] = any ? (int16_t)n++ : (int16_t)-1;
    }
    uint8_t *ci = (uint8_t *)malloc((size_t)(n ? n : 1) * TILE_BYTES);
    uint8_t *cm = (uint8_t *)malloc((size_t)(n ? n : 1) * TILE_BYTES);
    if (!ci || !cm) {
        free(slot);
        free(ci);
        free(cm);
        return;
    }
    for (int32_t c = 0; c < CELLS; c++) {
        if (slot[c] < 0)
            continue;
        const int32_t x0 = (c % COLS) * TILE, y0 = (c / COLS) * TILE;
        for (int32_t y = 0; y < TILE; y++) {
            memcpy(ci + (size_t)slot[c] * TILE_BYTES + (size_t)y * TILE, d->idx + (size_t)(y0 + y) * PITCH_W + x0, TILE);
            memcpy(cm + (size_t)slot[c] * TILE_BYTES + (size_t)y * TILE, d->mask + (size_t)(y0 + y) * PITCH_W + x0, TILE);
        }
    }
    free(d->idx);
    free(d->mask);
    d->idx = d->mask = NULL;
    d->slot = slot;
    d->cidx = ci;
    d->cmask = cm;
    d->ncells = n;
}

static void read_mod(const char *slug, const char *dir, const uint8_t *pal)
{
    char path[1400];
    int len = 0;
    snprintf(path, sizeof path, "%s/mod.json", dir);
    char *json = slurp(path, &len);
    const char *arr;
    int arrl;
    if (!json)
        return;
    if (mjson_find(json, len, "$.pitch_decals", &arr, &arrl) == MJSON_TOK_ARRAY) {
        int off = 0, ko, kl, vo, vl, vt;
        while ((off = mjson_next(arr, arrl, off, &ko, &kl, &vo, &vl, &vt)) != 0 && s_decals < MAX_DECALS) {
            if (vt != MJSON_TOK_OBJECT)
                continue;
            const char *it = arr + vo;
            const int itl = vl;
            Decal *d = &s_decal[s_decals];
            char image[256] = "", sprite[32] = "";
            int rep = 0;
            memset(d, 0, sizeof *d);
            snprintf(d->slug, sizeof d->slug, "%s", slug);
            mjson_get_string(it, itl, "$.setting", d->setting, (int)sizeof d->setting);
            mjson_get_string(it, itl, "$.image", image, (int)sizeof image);
            mjson_get_string(it, itl, "$.sprite", sprite, (int)sizeof sprite);
            mjson_get_bool(it, itl, "$.replace", &rep);
            d->replace = (uint8_t)(rep != 0);
            d->sprite = strcmp(sprite, "goal_top") == 0 ? IMG_GOAL_TOP
                      : strcmp(sprite, "goal_bottom") == 0 ? IMG_GOAL_BOTTOM : 0;
            {   /* the pitches, none: all six */
                const char *pa;
                int pal2;
                if (mjson_find(it, itl, "$.pitches", &pa, &pal2) == MJSON_TOK_ARRAY) {
                    int po = 0, pko, pkl, pvo, pvl, pvt;
                    while ((po = mjson_next(pa, pal2, po, &pko, &pkl, &pvo, &pvl, &pvt)) != 0) {
                        const int n = atoi(pa + pvo);
                        if (pvt == MJSON_TOK_NUMBER && n >= 1 && n <= 6)
                            d->pitches |= (uint8_t)(1u << n);
                    }
                } else
                    d->pitches = 0x7E;
            }
            {   /* the modes, none: both */
                const char *ma;
                int mal;
                if (mjson_find(it, itl, "$.modes", &ma, &mal) == MJSON_TOK_ARRAY) {
                    int mo = 0, mko, mkl, mvo, mvl, mvt;
                    while ((mo = mjson_next(ma, mal, mo, &mko, &mkl, &mvo, &mvl, &mvt)) != 0)
                        if (mvt == MJSON_TOK_STRING)
                            d->modes |= (uint8_t)(strncmp(ma + mvo, "\"training\"", 10) == 0 ? 2
                                                  : strncmp(ma + mvo, "\"match\"", 7) == 0 ? 1 : 0);
                } else
                    d->modes = 3;
            }
            {   /* the setting's default, from the mod's own "settings" */
                const char *sa;
                int sal;
                d->def = 1;
                if (d->setting[0] && mjson_find(json, len, "$.settings", &sa, &sal) == MJSON_TOK_ARRAY) {
                    int so = 0, sko, skl, svo, svl, svt;
                    while ((so = mjson_next(sa, sal, so, &sko, &skl, &svo, &svl, &svt)) != 0) {
                        char key[40] = "", dv[16] = "";
                        mjson_get_string(sa + svo, svl, "$.key", key, (int)sizeof key);
                        if (strcmp(key, d->setting) != 0)
                            continue;
                        if (mjson_get_string(sa + svo, svl, "$.default", dv, (int)sizeof dv) > 0)
                            d->def = !(strcmp(dv, "off") == 0 || strcmp(dv, "false") == 0 || strcmp(dv, "0") == 0);
                    }
                }
            }
            if (!image[0])
                continue;
            load_image(d, dir, image, pal);
            if (!d->idx && !d->slot)
                continue;
            {   /* "at": the image put at each place, into a pitch-sized one */
                const char *aa;
                int aal;
                if (!d->sprite && !d->slot && mjson_find(it, itl, "$.at", &aa, &aal) == MJSON_TOK_ARRAY) {
                    uint8_t *bi = (uint8_t *)calloc((size_t)PITCH_W * PITCH_H, 1);
                    uint8_t *bm = (uint8_t *)calloc((size_t)PITCH_W * PITCH_H, 1);
                    int ao = 0, ako, akl, avo, avl, avt, n = 0;
                    while (bi && bm && (ao = mjson_next(aa, aal, ao, &ako, &akl, &avo, &avl, &avt)) != 0 && n < MAX_AT) {
                        double px = 0, py = 0;
                        if (avt != MJSON_TOK_ARRAY || mjson_get_number(aa + avo, avl, "$[0]", &px) == 0 ||
                            mjson_get_number(aa + avo, avl, "$[1]", &py) == 0)
                            continue;
                        n++;
                        for (int32_t y = 0; y < d->h; y++)
                            for (int32_t x = 0; x < d->w; x++) {
                                const int32_t tx = (int32_t)px + x, ty = (int32_t)py + y;
                                if (tx < 0 || ty < 0 || tx >= PITCH_W || ty >= PITCH_H || !d->mask[(size_t)y * d->w + x])
                                    continue;
                                bi[(size_t)ty * PITCH_W + tx] = d->idx[(size_t)y * d->w + x];
                                bm[(size_t)ty * PITCH_W + tx] = 1;
                            }
                    }
                    if (bi && bm) {
                        free(d->idx);
                        free(d->mask);
                        d->idx = bi;
                        d->mask = bm;
                        d->w = PITCH_W;
                        d->h = PITCH_H;
                    } else {
                        free(bi);
                        free(bm);
                    }
                }
            }
            if (!d->sprite && (d->w != PITCH_W || d->h != PITCH_H)) {
                fprintf(stderr, "[pitchdecals] %s: %s is %dx%d, a pitch's is %dx%d -- left out\n",
                        slug, image, (int)d->w, (int)d->h, PITCH_W, PITCH_H);
                free(d->idx);
                free(d->mask);
                continue;
            }
            if (!d->sprite && !d->slot)
                make_sparse(d);
            if (test_on())
                fprintf(stderr, "[pitchdecals] %s: %s (%s%s, pitches 0x%02x, modes %d, setting %s, default %s)\n", slug, image,
                        d->sprite ? "sprite" : d->replace ? "the whole pitch" : "on the pitch",
                        d->sprite == IMG_GOAL_TOP ? " goal_top" : d->sprite == IMG_GOAL_BOTTOM ? " goal_bottom" : "",
                        d->pitches, (int)d->modes, d->setting[0] ? d->setting : "-", d->def ? "on" : "off");
            s_decals++;
        }
    }
    if (mjson_find(json, len, "$.pitch_sounds", &arr, &arrl) == MJSON_TOK_ARRAY) {
        int off = 0, ko, kl, vo, vl, vt;
        while ((off = mjson_next(arr, arrl, off, &ko, &kl, &vo, &vl, &vt)) != 0 && s_sounds < MAX_SOUNDS) {
            if (vt != MJSON_TOK_OBJECT)
                continue;
            const char *it = arr + vo;
            const int itl = vl;
            Sound *so = &s_sound[s_sounds];
            char file[256] = "";
            double v = 100;
            memset(so, 0, sizeof *so);
            snprintf(so->slug, sizeof so->slug, "%s", slug);
            mjson_get_string(it, itl, "$.setting", so->setting, (int)sizeof so->setting);
            mjson_get_string(it, itl, "$.sound", file, (int)sizeof file);
            {
                char ev[16] = "";
                mjson_get_string(it, itl, "$.event", ev, (int)sizeof ev);
                so->event = strcmp(ev, "goal") == 0 ? EVENT_GOAL : 0;
            }
            mjson_get_number(it, itl, "$.volume", &v);
            so->volume = v < 1 ? 1 : v > 127 ? 127 : (int32_t)v;
            {
                const char *pa;
                int pal2;
                if (mjson_find(it, itl, "$.pitches", &pa, &pal2) == MJSON_TOK_ARRAY) {
                    int po = 0, pko, pkl, pvo, pvl, pvt;
                    while ((po = mjson_next(pa, pal2, po, &pko, &pkl, &pvo, &pvl, &pvt)) != 0) {
                        const int n = atoi(pa + pvo);
                        if (pvt == MJSON_TOK_NUMBER && n >= 1 && n <= 6)
                            so->pitches |= (uint8_t)(1u << n);
                    }
                } else
                    so->pitches = 0x7E;
            }
            so->def = 1;
            {
                const char *sa;
                int sal;
                if (so->setting[0] && mjson_find(json, len, "$.settings", &sa, &sal) == MJSON_TOK_ARRAY) {
                    int so2 = 0, sko, skl, svo, svl, svt;
                    while ((so2 = mjson_next(sa, sal, so2, &sko, &skl, &svo, &svl, &svt)) != 0) {
                        char key[40] = "", dv[16] = "";
                        mjson_get_string(sa + svo, svl, "$.key", key, (int)sizeof key);
                        if (strcmp(key, so->setting) == 0 &&
                            mjson_get_string(sa + svo, svl, "$.default", dv, (int)sizeof dv) > 0)
                            so->def = atoi(dv) > 1 ? atoi(dv) :     /* (a volume) */
                                      !(strcmp(dv, "off") == 0 || strcmp(dv, "false") == 0 || strcmp(dv, "0") == 0);
                    }
                }
            }
            if (!file[0])
                continue;
            snprintf(so->path, sizeof so->path, "%s/%s", dir, file);
            if (test_on())
                fprintf(stderr, "[pitchdecals] %s: %s (a sound, pitches 0x%02x, setting %s, volume %d)\n", slug, file,
                        so->pitches, so->setting[0] ? so->setting : "-", (int)so->volume);
            s_sounds++;
        }
    }
    free(json);
}

static void read_all(void)
{
    uint8_t pal[768];
    free_decals();
    if (s_soundPlaying < 0)
        free_sounds();
    DosGfx_BuildPalette(4, pal);        /* (the condition "normal": the pictures' grass) */
    for (int32_t i = 0; i < Mods_Count(); i++)
        if (strcmp(Mods_Id(i), SLUG) != 0)
            read_mod(Mods_Id(i), Mods_Dir(i), pal);
    s_read = 1;
}

/* ---- this pitch ---- */

/* The pitch file is the game's own: found where the game's data is, not in a mod's folder. */
static int32_t own_file(const char *rel)
{
    char a[1400], b[1400];
    const char *pa = swos_data_path(rel, a, sizeof a), *pb = swos_data_path_base(rel, b, sizeof b);
    return swos_data_exists(rel) && pa && pb && strcmp(pa, pb) == 0;
}

/* Why nothing is drawn on this pitch ("" something may be). */
static const char *why_not(int32_t pitch)
{
    char rel[300];
    if (pitch < 1 || pitch > 6)
        return "no pitch 1-6";
    if (Mods_IsOn("pitchmaps") && strcmp(ModApi_Setting("pitchmaps", "map", "off"), "off") != 0)
        return "a pitch map is shown (pitchmaps)";
    if (_gDosGraphics) {
        if (strcmp(_gDosGraphicsDir, "grafs_dos") != 0)
            return "not the PC game's graphics (SWOS 2020's)";
        if (AssetsCheck_PcFromSwos2020())
            return "the PC data was made from SWOS 2020";
        snprintf(rel, sizeof rel, "grafs_dos/PITCH%d.BLK", (int)pitch);
    } else if (_gOcsGraphics) {
        /* the Amiga 500's (grafs/): the same pitches, the lines, goals and benches where the PC's
         * have them (each grass of its own), so the same pictures -- and the palette is the same */
        snprintf(rel, sizeof rel, "grafs/SWCPICH%d.MAP", (int)pitch);
    } else {
        if (AssetsCheck_PcFromSwos2020())
            return "the PC data was made from SWOS 2020";
        snprintf(rel, sizeof rel, "grafs_aga/SWCPICH%d.MAP", (int)pitch);
        if (!swos_data_exists(rel))
            return "the Amiga's own pitches (not made from the PC's)";
    }
    if (!own_file(rel))
        return "the pitch comes from a mod";
    return "";
}

/* The decal is for this pitch, this kind of game, and its setting is on. */
static int32_t decal_on(const Decal *d)
{
    if (Moon_Active())
        return 0;               /* (on the moon: no stands, trees or nets -- moon_benches) */
    if (!(d->pitches & (1u << s_pitch)) || !(d->modes & (_trainingGame ? 2 : 1)))
        return 0;
    return !d->setting[0] || ModApi_SettingInt(d->slug, d->setting, d->def) != 0;
}

/* ---- the training ground's benches ----
 * The training ground has one bench, for the career's training game (the squad's two halves at
 * it). A match there -- the practice mod's TEAM TRAINING, two teams -- seats its teams where a
 * match's pitches have their two dugouts: on the grass, above and below that one bench.
 *   - A mod's picture where that bench is (the Component System's benches, a bench for each kind
 *     of game): grass where it was, the mod's benches over it.
 *   - None, a match: two benches where the teams sit -- the bench without the A / B on it, twice,
 *     and grass where it was.
 *   - None, a training game: the bench as it is.
 * OCS / ECS, AGA and PC alike (the same bench in the same place); not SWOS 2020's training ground
 * (a bench of its own).
 *
 * The bench is the training ground's own, its colours too: every pixel copied from one of the
 * old bench's (k black, s shadow, g grey, w white; '.' not the bench), so no palette is needed and
 * a wet or frozen pitch turns it as it turns the old one. The grass: the same column's cell ten
 * rows up (the stripes run down the pitch). */
enum { BENCH_X = 11, BENCH_W = 21, BENCH_H = 67, BENCH_OLD_Y = 417, BENCH_GRASS_UP = 10 };
static const int16_t k_benchY[2] = { 369, 465 };      /* (a match's dugouts, pitches 1-5: 368 / 464, one row taller -- the bodies and shadows line up) */
static const char *const k_bench[BENCH_H] = {
    "..wggggggggggwwg.....", ".wgssssssssssggs.....", "gsgggggggggggwwg.....",
    "sgwssssssssssggs.....", "gswggggggggggwwg.....", "sggssssssssssggs.....",
    "gsgggggggggggwwg.....", "sgwssssssssssggs.....", "gswggggggggggwwg.....",
    "sggssssssssssggs.....", "gsgggggggggggwwgs....", "sgwssssssssssggsss...",
    "gswggggggggggwwgsss..", "sggssssssssssggsssss.", "gsgggggggggggwwgsssss",
    "sgwssssssssssggssssss", "gswggggggggggwwgsssss", "sggssssssssssggssssss",
    "gsgggggggggggwwgsssss", "sgwssssssssssggssssss", "gswggggggggggwwgsssss",
    "sggssssssssssggssssss", "gsgggggggggggwwgsssss", "sgwssssssssssggssssss",
    "gswggggggggggwwgsssss", "sggssssssssssggssssss", "gsgggggggggggwwgsssss",
    "sgwssssssssssggssssss", "gswggggggggggwwgsssss", "sggssssssssssggssssss",
    "gsgggggggggggwwgsssss", "sgwssssssssssggssssss", "gswggggggggggwwgsssss",
    "sggssssssssssggssssss", "gsgggggggggggwwgsssss", "sgwssssssssssggssssss",
    "gswggggggggggwwgsssss", "sggssssssssssggssssss", "gsgggggggggggwwgsssss",
    "sgwssssssssssggssssss", "gswggggggggggwwgsssss", "sggssssssssssggssssss",
    "gsgggggggggggwwgsssss", "sgwssssssssssggssssss", "gswggggggggggwwgsssss",
    "sggssssssssssggssssss", "gsgggggggggggwwgsssss", "sgwssssssssssggssssss",
    "gswggggggggggwwgsssss", "sggssssssssssggssssss", "gswggggggggggwwgsssss",
    "sgsssssssssssssssssss", "gskkkkkkkkkkkkkksssss", "skkskskskskskskksssss",
    "kskskskskskskskksssss", "kskskskskskskskksssss", "kskskskskskskskksssss",
    "kskskskskskskskksssss", "kskskskskskskskksssss", "kskskskskskskskksssss",
    "kskskskskskskskksssss", "kkkkkkkkkkkkkkkksssss", ".ssssssssssssssssssss",
    "..sssssssssssssssssss", "...ssssssssssssssssss", "....sssssssssssssssss",
    ".....ssssssssssssssss",
};
static const char k_benchRoles[4] = { 'k', 's', 'g', 'w' };
static const uint8_t k_benchRef[4][2] = { { 2, 52 }, { 3, 1 }, { 3, 0 }, { 2, 0 } };  /* x, y in it */
static int32_t s_benches;       /* drawing the two on this pitch */
static int32_t s_moonBench;     /* MOON's training game: its one bench (moon_benches) */
static int32_t s_benchClear;    /* grass where the old bench is */
static uint8_t s_benchIdx[4];   /* the old bench's entry for each role */

static int32_t engine_px(int32_t x, int32_t y)
{
    const uint8_t *t = _s_pitchFullPtrs[(y / TILE) * COLS + x / TILE];
    return t ? t[(y % TILE) * TILE + x % TILE] : -1;
}

/* Why the training ground keeps its one bench ("" it gets two): what its files say
 * (benches_files_why_not), then the loaded pitch (benches_why_not). */
static const char *benches_files_why_not(int32_t pitch)
{
    const char *rel;
    if (pitch != 6)
        return "not the training ground";
    if (Mods_IsOn("pitchmaps") && strcmp(ModApi_Setting("pitchmaps", "map", "off"), "off") != 0)
        return "a pitch map is shown (pitchmaps)";
    if (_gDosGraphics) {
        if (strcmp(_gDosGraphicsDir, "grafs_dos") != 0)
            return "SWOS 2020's graphics";
        rel = "grafs_dos/PITCH6.BLK";
    } else if (_gOcsGraphics || !swos_data_exists("grafs_aga/SWCPICH6.MAP")) {
        rel = "grafs/SWCPICH6.MAP";
    } else {
        rel = "grafs_aga/SWCPICH6.MAP";
    }
    if (AssetsCheck_PcFromSwos2020() && !_gOcsGraphics)
        return "the PC data was made from SWOS 2020";
    if (!own_file(rel))
        return "the pitch comes from a mod";
    return "";
}

static const char *benches_why_not(int32_t pitch)
{
    const char *why = benches_files_why_not(pitch);
    if (why[0])
        return why;
    for (int32_t r = 0; r < 4; r++) {
        const int32_t e = engine_px(BENCH_X + k_benchRef[r][0], BENCH_OLD_Y + k_benchRef[r][1]);
        if (e < 0)
            return "no pitch tiles";
        s_benchIdx[r] = (uint8_t)e;
        for (int32_t q = 0; q < r; q++)
            if (s_benchIdx[q] == s_benchIdx[r])
                return "no bench where the game's is";      /* (four colours, four entries) */
    }
    return "";
}

/* A decal on now draws where the old bench is: the mod brings the benches. */
static int32_t decal_at_bench(void)
{
    for (int32_t i = 0; i < s_decals; i++) {
        const Decal *d = &s_decal[i];
        if (d->sprite || !decal_on(d))
            continue;
        if (d->replace)
            return 0;               /* (a whole pitch: its own grass where the bench was) */
        for (int32_t y = BENCH_OLD_Y; y < BENCH_OLD_Y + BENCH_H; y++)
            for (int32_t x = BENCH_X; x < BENCH_X + BENCH_W; x++)
            {
                uint8_t e;
                if (decal_px(d, x, y, &e))
                    return 1;
            }
    }
    return 0;
}

static void benches_work_out(int32_t pitch, int32_t decalsOn)
{
    const char *why = benches_why_not(pitch);
    s_benches = s_benchClear = 0;
    if (!why[0] && decalsOn && decal_at_bench()) {
        s_benchClear = 1;           /* (the mod's benches, over grass) */
        why = "";
    } else if (!why[0] && _trainingGame && !getenv("SWOS_PITCHDECALS_BENCHES")) {
        why = "a training game (its halves at the one bench)";
    } else if (!why[0]) {
        s_benchClear = s_benches = 1;
    }
    if (!s_benchClear) {
        if (test_on() && pitch == 6)
            fprintf(stderr, "[pitchdecals] training ground: its bench -- %s\n", why);
        return;
    }
    const int32_t y0 = s_benches ? k_benchY[0] : BENCH_OLD_Y;
    const int32_t y1 = s_benches ? k_benchY[1] + BENCH_H - 1 : BENCH_OLD_Y + BENCH_H - 1;
    for (int32_t row = y0 / TILE; row <= y1 / TILE; row++)
        for (int32_t col = 0; col <= (BENCH_X + BENCH_W - 1) / TILE; col++)
            s_cover[row * COLS + col] = 1;
    s_on = 1;
    if (test_on())
        fprintf(stderr, "[pitchdecals] training ground: %s\n",
                s_benches ? "two benches (a match there)" : "grass for the old bench (a mod's benches)");
}

/* MOON (src/moon_world.c): no decals there (decal_on), and the demo's crater pitch -- every pitch
 * on the moon, the training ground too -- has the original's two dugouts of its own (x 11-47,
 * y 368 and 464: cells 0-1 of rows 23-27 and 29-33, the same tiles twice, grass at row 22). A
 * match keeps them, a match on the training ground too (the practice mod's TEAM TRAINING: two
 * teams, as the Component System's benches_match). The career's training game has one bench in
 * the middle (as its bench_training, the training ground's): the upper dugout's tiles three rows
 * down (rows 26-30, y 416: where that game seats the squad), the rest of both grass. */
enum { MOON_DUG_TOP = 23, MOON_DUG_ROWS = 5, MOON_DUG_GAP = 6, MOON_GRASS_ROW = 22, MOON_BENCH_TOP = 26 };

static const uint8_t *moon_source(int32_t cell)
{
    const int32_t row = cell / COLS, col = cell % COLS;
    if (row >= MOON_BENCH_TOP && row < MOON_BENCH_TOP + MOON_DUG_ROWS)
        return _s_pitchFullPtrs[(MOON_DUG_TOP + row - MOON_BENCH_TOP) * COLS + col];
    return _s_pitchFullPtrs[MOON_GRASS_ROW * COLS + col];
}

static void moon_benches(void)
{
    if (!_trainingGame) {
        if (test_on())
            fprintf(stderr, "[pitchdecals] MOON: the crater pitch's own two dugouts\n");
        return;
    }
    for (int32_t r = 0; r < MOON_DUG_ROWS; r++)
        for (int32_t c = 0; c < 2; c++) {
            const uint8_t *up = _s_pitchFullPtrs[(MOON_DUG_TOP + r) * COLS + c];
            if (!up || up != _s_pitchFullPtrs[(MOON_DUG_TOP + MOON_DUG_GAP + r) * COLS + c] ||
                up == _s_pitchFullPtrs[MOON_GRASS_ROW * COLS + c]) {
                fprintf(stderr, "[pitchdecals] MOON: not the demo's dugouts where they were: the pitch as it is\n");
                return;
            }
        }
    for (int32_t row = MOON_DUG_TOP; row < MOON_DUG_TOP + MOON_DUG_GAP + MOON_DUG_ROWS; row++)
        for (int32_t c = 0; c < 2; c++)
            s_cover[row * COLS + c] = 1;
    s_moonBench = 1;
    s_on = 1;
    fprintf(stderr, "[pitchdecals] MOON: a training game -- one bench, in the middle\n");
}

/* A cell of the bench's: grass where the old bench was, then the two (s_benches). */
static void bench_cell(uint8_t *t, int32_t cell)
{
    const int32_t x0 = (cell % COLS) * TILE, y0 = (cell / COLS) * TILE;
    const uint8_t *grass = _s_pitchFullPtrs[cell - BENCH_GRASS_UP * COLS];
    for (int32_t y = 0; y < TILE; y++)
        for (int32_t x = 0; x < TILE; x++) {
            const int32_t wx = x0 + x, wy = y0 + y;
            uint8_t *p = &t[y * TILE + x];
            if (grass && s_benchClear && wx >= BENCH_X && wx < BENCH_X + BENCH_W && wy >= BENCH_OLD_Y && wy < BENCH_OLD_Y + BENCH_H)
                *p = grass[y * TILE + x];
            for (int32_t b = 0; b < 2 && s_benches; b++) {
                const int32_t bx = wx - BENCH_X, by = wy - k_benchY[b];
                if (bx < 0 || bx >= BENCH_W || by < 0 || by >= BENCH_H)
                    continue;
                for (int32_t r = 0; r < 4; r++)
                    if (k_bench[by][bx] == k_benchRoles[r])
                        *p = s_benchIdx[r];
            }
        }
}

static void work_out(void)
{
    int32_t pitch = s_dosPitch ? s_dosPitch : (int32_t)(_pitchNumberAndType >> 8) + 1;
    const char *why;
    s_ready = 1;
    s_on = 0;
    s_cells = 0;
    s_pitch = pitch;
    memset(s_cover, 0, sizeof s_cover);
    memset(s_key, 0, sizeof s_key);
    s_useSprite[0] = s_useSprite[1] = 0;
    s_benches = s_benchClear = s_moonBench = 0;
    if (!s_read || s_readForPicture)    /* (a picture's reading: from before the match was set up) */
        read_all();
    s_readForPicture = 0;
    why = Moon_Active() ? "MOON (its pitch's own benches)" : s_decals ? why_not(pitch) : "no mod's decals";
    if (why[0] && test_on())
        fprintf(stderr, "[pitchdecals] pitch %d: nothing drawn -- %s\n", (int)pitch, why);
    for (int32_t i = 0; i < s_decals && !why[0]; i++) {
        const Decal *d = &s_decal[i];
        if (!decal_on(d))
            continue;
        if (d->sprite) {
            s_useSprite[d->sprite - IMG_GOAL_TOP] = 1;
            s_spriteDecal[d->sprite - IMG_GOAL_TOP] = i;
            s_on = 1;
            continue;
        }
        for (int32_t c = 0; c < CELLS; c++) {
            if (s_cover[c])
                continue;
            const int32_t x0 = (c % COLS) * TILE, y0 = (c / COLS) * TILE;
            int32_t any = d->replace;
            for (int32_t y = 0; y < TILE && !any; y++)
                for (int32_t x = 0; x < TILE && !any; x++)
                {
                    uint8_t e;
                    any = decal_px(d, x0 + x, y0 + y, &e);
                }
            s_cover[c] = (uint8_t)(any != 0);
        }
        s_on = 1;
    }
    if (Moon_Active())
        moon_benches();
    else
        benches_work_out(pitch, !why[0]);  /* (the training ground's: before the mod's pictures) */
    s_cells = 0;
    for (int32_t c = 0; c < CELLS; c++)
        s_cells += s_cover[c];
    if (test_on() && !why[0]) {
        fprintf(stderr, "[pitchdecals] pitch %d (%s, %s): %d cells, goal fronts %s/%s\n", (int)pitch,
                _gDosGraphics ? "PC graphics" : "Amiga graphics", _trainingGame ? "training" : "match", (int)s_cells,
                s_useSprite[0] ? "top" : "-", s_useSprite[1] ? "bottom" : "-");
    }
}

/* A cell's tile: the engine's (or the replacement's) with every decal on it over it. */
static const uint8_t *cell_tile(int32_t cell, const uint8_t *engineTile)
{
    if (cell < 0 || cell >= CELLS || !s_cover[cell] || !engineTile)
        return engineTile;
    if (s_key[cell] == engineTile)
        return s_tile[cell];
    {
        uint8_t *t = s_tile[cell];
        const int32_t x0 = (cell % COLS) * TILE, y0 = (cell / COLS) * TILE;
        memcpy(t, s_moonBench ? moon_source(cell) : engineTile, TILE_BYTES);
        if (s_benchClear || s_benches)   /* (the pitch's own entries: nothing to remap) */
            bench_cell(t, cell);
        for (int32_t i = 0; i < s_decals; i++) {
            const Decal *d = &s_decal[i];
            if (d->sprite || !decal_on(d))
                continue;
            for (int32_t y = 0; y < TILE; y++)
                for (int32_t x = 0; x < TILE; x++) {
                    uint8_t e;
                    if (decal_px(d, x0 + x, y0 + y, &e))
                        t[y * TILE + x] = e;
                }
        }
        /* as the engine does with its own tiles (pitch.c dos_load_pitch): off the entries the
         * Jaguar tier and the kit variants take, to their twins (the same colour) */
        JagGfx_RemapDonated(t, TILE_BYTES);
        KitPalette_RemapPitch(t, TILE_BYTES);
        s_key[cell] = engineTile;
        return t;
    }
}

/* SWOS_PITCHDECALS_DUMP: the pitch as drawn, every cell, to a PNG. */
static void dump_pitch(void)
{
    const char *path = getenv("SWOS_PITCHDECALS_DUMP");
    uint8_t pal[768];
    uint8_t *rgb;
    if (!path || !path[0] || !(rgb = (uint8_t *)malloc((size_t)PITCH_W * PITCH_H * 3)))
        return;
    DosGfx_BuildPalette((int)(_pitchNumberAndType & 0xFF), pal);
    if (!_gDosGraphics) {       /* (the Amiga tiers: the match's own sixteen, 12-bit -- MOON's greys too) */
        extern uint16_t _gamePalette[];
        for (int32_t i = 0; i < 16; i++) {
            const uint16_t v = _gamePalette[i];
            pal[i * 3] = (uint8_t)(((v >> 8) & 15) * 17);
            pal[i * 3 + 1] = (uint8_t)(((v >> 4) & 15) * 17);
            pal[i * 3 + 2] = (uint8_t)((v & 15) * 17);
        }
    }
    for (int32_t c = 0; c < CELLS; c++) {
        const uint8_t *t = _s_pitchFullPtrs[c];
        const int32_t x0 = (c % COLS) * TILE, y0 = (c / COLS) * TILE;
        if (s_on && s_cells)
            t = cell_tile(c, t);
        for (int32_t y = 0; y < TILE; y++)
            for (int32_t x = 0; x < TILE; x++) {
                const uint8_t e = t ? t[y * TILE + x] : 0;
                memcpy(rgb + ((size_t)(y0 + y) * PITCH_W + x0 + x) * 3, pal + e * 3, 3);
            }
    }
    stbi_write_png(path, PITCH_W, PITCH_H, 3, rgb, PITCH_W * 3);
    fprintf(stderr, "[pitchdecals] the pitch as drawn: %s\n", path);
    free(rgb);
}

/* ---- the pitch's sounds ---- */

extern void AudioSDL_PcmPlay16(int voice, const int16_t *data, uint32_t len, int rate, int volume, int loops);
extern void AudioSDL_PcmPlay16Stereo(int voice, const int16_t *data, uint32_t frames, int rate, int volume, int loops);

/* A sound's volume, 0 when its setting is off: the setting's own number when it is one (a volume
 * to choose: "choices": ["off", "10", ... "100"]), else "volume" -- on and off. */
static int32_t sound_volume(const Sound *so)
{
    const int32_t v = so->setting[0] ? ModApi_SettingInt(so->slug, so->setting, so->def) : 1;
    return v <= 0 ? 0 : v == 1 ? so->volume : v > 127 ? 127 : v;
}

static void sound_play(int voice, const Sound *so, int loops)
{
    const int32_t vol = sound_volume(so);
    if (so->channels == 2)
        AudioSDL_PcmPlay16Stereo(voice, so->pcm, so->frames, so->rate, vol, loops);
    else
        AudioSDL_PcmPlay16(voice, so->pcm, so->frames, so->rate, vol, loops);
}
extern void AudioSDL_PcmStop(int voice);
extern int  AudioSDL_PcmPlaying(int voice);

/* The sound, 16-bit, mono or stereo as the file is, played round and round as it is: a WAV sample
 * for sample, an MP3 as dr_mp3 decodes it -- which takes its encoder's delay and padding off
 * itself (its LAME tag; measured on a loop, 2026-11-26: every sample in its place), so a loop made
 * to loop still does. */
static void decode_sound(Sound *so)
{
    const size_t len = strlen(so->path);
    if (len > 4 && (strcmp(so->path + len - 4, ".wav") == 0 || strcmp(so->path + len - 4, ".WAV") == 0)) {
        SDL_AudioSpec spec;
        Uint8 *buf = NULL;
        Uint32 bytes = 0;
        SDL_AudioCVT cvt;
        int ch;
        if (!SDL_LoadWAV(so->path, &spec, &buf, &bytes)) {
            fprintf(stderr, "[pitchdecals] %s: %s\n", so->path, SDL_GetError());
            so->failed = 1;
            return;
        }
        ch = spec.channels >= 2 ? 2 : 1;
        if (SDL_BuildAudioCVT(&cvt, spec.format, spec.channels, spec.freq, AUDIO_S16SYS, (Uint8)ch, spec.freq) < 0 ||
            !(cvt.buf = (Uint8 *)malloc((size_t)bytes * (cvt.len_mult > 0 ? cvt.len_mult : 1) + 16))) {
            SDL_FreeWAV(buf);
            so->failed = 1;
            return;
        }
        cvt.len = (int)bytes;
        memcpy(cvt.buf, buf, bytes);
        SDL_FreeWAV(buf);
        if (cvt.needed)
            SDL_ConvertAudio(&cvt);
        so->pcm = (int16_t *)cvt.buf;
        so->channels = ch;
        so->frames = (uint32_t)(cvt.needed ? cvt.len_cvt : cvt.len) / (2u * (uint32_t)ch);
        so->rate = spec.freq;
        return;
    }
    {
        int flen = 0;
        char *file = slurp(so->path, &flen);
        drmp3_config cfg;
        drmp3_uint64 n = 0;
        int16_t *pcm = file ? drmp3_open_memory_and_read_pcm_frames_s16(file, (size_t)flen, &cfg, &n, NULL) : NULL;
        free(file);
        if (!pcm || !n || !cfg.channels) {
            fprintf(stderr, "[pitchdecals] %s: not an MP3 that can be read\n", so->path);
            so->failed = 1;
            drmp3_free(pcm, NULL);
            return;
        }
        so->channels = cfg.channels >= 2 ? 2 : 1;
        so->pcm = (int16_t *)malloc((size_t)n * (size_t)so->channels * sizeof *so->pcm);
        if (!so->pcm) {
            drmp3_free(pcm, NULL);
            so->failed = 1;
            return;
        }
        for (drmp3_uint64 i = 0; i < n; i++)
            for (int32_t c = 0; c < so->channels; c++)
                so->pcm[i * (drmp3_uint64)so->channels + (drmp3_uint64)c] = pcm[i * cfg.channels + (drmp3_uint32)c];
        drmp3_free(pcm, NULL);
        so->frames = (uint32_t)n;
        so->rate = (int32_t)cfg.sampleRate;
    }
}

static void sound_stop(void)
{
    if (s_soundPlaying >= 0)
        AudioSDL_PcmStop(VOICE_AMBIENCE);
    s_soundPlaying = -1;
}

/* Each frame of a match: the pitch's sound going, or stopped when its setting is off. */
static void sound_event(uint8_t event, uint16_t arg);

static void match_frame(void)
{
    const int32_t pitch = (int32_t)(_pitchNumberAndType >> 8) + 1;
    int32_t want = -1;
    {   /* SWOS_PITCHDECALS_TEST_GOAL=<n>: a goal's sound event at the match's n-th frame (the test) */
        static int32_t n;
        const char *at = getenv("SWOS_PITCHDECALS_TEST_GOAL");
        if (at && ++n == atoi(at))
            sound_event(20, 0);
    }
    if (!s_read)
        read_all();
    for (int32_t i = 0; i < s_sounds && want < 0; i++) {
        const Sound *so = &s_sound[i];
        if (!so->event && (so->pitches & (1u << pitch)) && !so->failed && sound_volume(so) > 0)
            want = i;
    }
    if (pitch != 6 || Moon_Active())
        want = -1;          /* only the training ground: the one place with no crowd to hear (not the moon's) */
    if (want < 0) {
        sound_stop();
        return;
    }
    if (s_soundPlaying == want && AudioSDL_PcmPlaying(VOICE_AMBIENCE))
        return;
    if (!s_sound[want].pcm && !s_sound[want].failed)
        decode_sound(&s_sound[want]);
    if (!s_sound[want].pcm)
        return;
    sound_play(VOICE_AMBIENCE, &s_sound[want], -1);
    s_soundPlaying = want;
    if (test_on())
        fprintf(stderr, "[pitchdecals] pitch %d: %s, round and round (%u frames at %d Hz, %s)\n", (int)pitch,
                s_sound[want].path, (unsigned)s_sound[want].frames, (int)s_sound[want].rate,
                s_sound[want].channels == 2 ? "stereo" : "mono");
}

/* The game's sound events (dos_sound.h), every run and a replay's: at a goal on the training
 * ground, a mod's "event": "goal" sound once. (A rollback plays a frame again: the same goal within
 * two seconds is not cheered twice.) */
static void sound_event(uint8_t event, uint16_t arg)
{
    static uint32_t s_last;
    const uint32_t now = SDL_GetTicks();
    (void)arg;
    if (event != 20 /* DOS_EV_GOAL */ && event != 21 /* DOS_EV_OWN_GOAL */)
        return;
    if (Moon_Active())
        return;                 /* (no mod's sounds on the moon) */
    if ((_pitchNumberAndType >> 8) != 5 && !getenv("SWOS_PITCHDECALS_ANY_PITCH"))   /* (the test: any) */
        return;
    if (s_last && now - s_last < 2000)
        return;
    if (!s_read)
        read_all();
    for (int32_t i = 0; i < s_sounds; i++) {
        Sound *so = &s_sound[i];
        if (so->event != EVENT_GOAL || so->failed ||
            sound_volume(so) == 0)
            continue;
        if (!so->pcm)
            decode_sound(so);
        if (!so->pcm)
            continue;
        sound_play(VOICE_EVENT, so, 0);
        s_last = now;
        if (test_on())
            fprintf(stderr, "[pitchdecals] a goal on the training ground: %s\n", so->path);
        return;
    }
}

static void match_ended(const ModMatchResult *result)
{
    (void)result;
    sound_stop();
}

/* Out of the match (its end, an abandoned one): the sound with it. */
static void frame_drawn(void)
{
    if (s_soundPlaying >= 0 && !ModApi_InMatch())
        sound_stop();
}

/* ---- the hooks ---- */

static void pitch_dropped(void)
{
    s_ready = 0;
    s_dosPitch = 0;
    s_read = 0;             /* (the mods and their settings may have changed since the last match) */
}

static void pitch_loaded(const char *dir, int32_t pitchNumber)
{
    (void)dir;
    s_dosPitch = pitchNumber;
    s_ready = 0;
}

/* The training ground's benches in a match's picture, as benches_work_out and bench_cell make
 * them of the loaded pitch: grass where its one bench is, and -- no mod bringing benches -- that
 * bench twice, where a match's teams sit. */
static void picture_benches(uint8_t *rgba, int32_t modBenches)
{
    uint8_t ref[4][3];
    for (int32_t r = 0; r < 4; r++) {
        memcpy(ref[r], rgba + ((size_t)(BENCH_OLD_Y + k_benchRef[r][1]) * PITCH_W + BENCH_X + k_benchRef[r][0]) * 4, 3);
        for (int32_t q = 0; q < r; q++)
            if (memcmp(ref[q], ref[r], 3) == 0)
                return;                 /* (no bench where the game's is) */
    }
    for (int32_t y = BENCH_OLD_Y; y < BENCH_OLD_Y + BENCH_H; y++)
        memcpy(rgba + ((size_t)y * PITCH_W + BENCH_X) * 4,
               rgba + ((size_t)(y - BENCH_GRASS_UP * TILE) * PITCH_W + BENCH_X) * 4, (size_t)BENCH_W * 4);
    for (int32_t b = 0; b < 2 && !modBenches; b++)
        for (int32_t by = 0; by < BENCH_H; by++)
            for (int32_t bx = 0; bx < BENCH_W; bx++)
                for (int32_t r = 0; r < 4; r++)
                    if (k_bench[by][bx] == k_benchRoles[r])
                        memcpy(rgba + ((size_t)(k_benchY[b] + by) * PITCH_W + BENCH_X + bx) * 4, ref[r], 3);
}

/* ModApi_PitchPicture: what a match on pitch `number` would show of this mod's, over its picture:
 * the decals and the training ground's benches. Not the goals' fronts (sprites). */
static void pitch_picture(int32_t number, uint8_t *rgba)
{
    uint8_t pal[768];
    const int32_t was = s_pitch;
    int32_t decalsOn;
    if (Moon_Active())
        return;
    if (!s_read) {
        read_all();
        s_readForPicture = 1;
    }
    decalsOn = s_decals && !why_not(number)[0];
    DosGfx_BuildPalette(4, pal);
    s_pitch = number;
    if (number == 6 && !benches_files_why_not(6)[0])
        picture_benches(rgba, decalsOn && decal_at_bench());
    if (!decalsOn) {
        s_pitch = was;
        return;
    }
    for (int32_t i = 0; i < s_decals; i++) {
        const Decal *d = &s_decal[i];
        if (d->sprite || !decal_on(d))
            continue;
        for (int32_t y = 0; y < PITCH_H; y++)
            for (int32_t x = 0; x < PITCH_W; x++) {
                uint8_t e;
                if (decal_px(d, x, y, &e))
                    memcpy(rgba + ((size_t)y * PITCH_W + x) * 4, pal + e * 3, 3);
            }
    }
    s_pitch = was;
}

static ModPitchTileFn pitch_tiles(void)
{
    if (!s_ready) {
        work_out();
        dump_pitch();
    }
    return s_on && s_cells ? cell_tile : NULL;
}

/* The goal's front `image` at the world's (wx, wy), drawn at the frame's (sx, sy): 1 when ours was
 * drawn in its place. */
static int32_t front_instead(uint16_t image, int32_t sx, int32_t sy)
{
    int32_t w = 0, h = 0, stride = 0;
    if (image != IMG_GOAL_TOP && image != IMG_GOAL_BOTTOM)
        return 0;
    if (!s_ready)
        work_out();
    if (!s_on || !s_useSprite[image - IMG_GOAL_TOP])
        return 0;
    {
        const Decal *d = &s_decal[s_spriteDecal[image - IMG_GOAL_TOP]];
        uint8_t *frame = ModApi_FigureFrame(&stride, sx, sy, d->w, d->h);
        ModApi_ScreenSize(&w, &h);
        if (!frame || !d->idx)
            return 0;
        for (int32_t y = 0; y < d->h; y++) {
            const int32_t fy = sy + y;
            if (fy < 0 || fy >= h)
                continue;
            for (int32_t x = 0; x < d->w; x++) {
                const int32_t fx = sx + x;
                if (fx >= 0 && fx < w && d->mask[(size_t)y * d->w + x])
                    frame[(size_t)fy * stride + fx] = d->idx[(size_t)y * d->w + x];
            }
        }
    }
    return 1;
}

static int32_t sprite_draw(const struct Sprite *sprite, const struct SpriteGraphics *gfx, int16_t *x, int16_t *y)
{
    if (!sprite || !gfx)
        return 0;
    return front_instead((uint16_t)sprite->imageIndex, *x + _menu_draw_x_offset, *y);
}

static int32_t replay_sprite_draw(uint16_t image, int16_t left, int16_t top, int16_t sx, int16_t sy)
{
    (void)left;
    (void)top;
    return front_instead(image, sx, sy);
}

const ModDef ModDef_pitchdecals = {
    .slug             = SLUG,
    .init             = decode_pictures,
    .pitchLoaded      = pitch_loaded,
    .pitchDropped     = pitch_dropped,
    .pitchTiles       = pitch_tiles,
    .pitchPicture     = pitch_picture,
    .spriteDraw       = sprite_draw,
    .replaySpriteDraw = replay_sprite_draw,
    .matchFrame       = match_frame,
    .matchEnded       = match_ended,
    .soundEvent       = sound_event,
    .frameDrawn       = frame_drawn,
};

#endif /* SWOS_SDL_BUILD */
