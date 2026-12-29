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
 * And the ad boards behind the top goal, in "advert_season" (the season being played where they
 * say '96/'97) and "advert_images" (a board from a picture): below, "the ad boards".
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
#include "moon_world.h"         /* Moon_OnPitch: no decals on the moon, the original's benches */
#include "swos_io.h"            /* swos_data_path, swos_data_path_base */
#include "world.h"              /* World_SeasonYear, World_FirstYear: the season on the ad boards */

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

/* ---- the ad boards: what the mods say ----
 * The three boards behind the top goal (adverts.c: images 113-136, eight 16 px tiles each, 128 x 18,
 * six lines shown at a time) are sprites, not the pitch: what a mod changes on them is drawn in
 * their place (advert_instead), the game's own graphics left as they are. */
enum { AD_COUNT = 3, AD_TILES = 8, AD_TILE_W = 16, AD_W = AD_TILES * AD_TILE_W, AD_H = 18,
       AD_FIRST = 113, MAX_AD_IMAGES = 16, AD_STILL_H = 7, AD_STILL_W = 144 };
typedef struct {
    char     slug[32], setting[40], choice[40], def[40];
    int32_t  advert;            /* 0-2 */
    int32_t  still;             /* a still board: painted on the pitch, never moving */
    uint8_t *rgba;              /* AD_W x AD_H (a still one: w x AD_STILL_H, w up to AD_STILL_W) */
    uint8_t *rgbaOcs;           /* a still one's picture for the OCS / ECS graphics (sixteen colours), or NULL */
    int32_t  w, wOcs;
} AdImage;
static AdImage s_adImage[MAX_AD_IMAGES];
static int32_t s_adImages;
static struct {
    char    slug[32], setting[40];
    int32_t def, there;
} s_adSeason;

static void free_ads(void)
{
    for (int32_t i = 0; i < s_adImages; i++) {
        stbi_image_free(s_adImage[i].rgba);
        stbi_image_free(s_adImage[i].rgbaOcs);
    }
    memset(s_adImage, 0, sizeof s_adImage);
    memset(&s_adSeason, 0, sizeof s_adSeason);
    s_adImages = 0;
}

/* A setting's "default" in the mod's own "settings" ("" none). */
static void setting_default(const char *json, int len, const char *key, char *out, int cap)
{
    const char *sa;
    int sal;
    out[0] = '\0';
    if (key[0] && mjson_find(json, len, "$.settings", &sa, &sal) == MJSON_TOK_ARRAY) {
        int so = 0, sko, skl, svo, svl, svt;
        while ((so = mjson_next(sa, sal, so, &sko, &skl, &svo, &svl, &svt)) != 0) {
            char k[40] = "";
            mjson_get_string(sa + svo, svl, "$.key", k, (int)sizeof k);
            if (strcmp(k, key) == 0) {
                if (mjson_get_string(sa + svo, svl, "$.default", out, cap) <= 0)
                    out[0] = '\0';
                return;
            }
        }
    }
}

static void read_ads(const char *slug, const char *dir, const char *json, int len)
{
    const char *ob;
    int obl;
    if (!s_adSeason.there && mjson_find(json, len, "$.advert_season", &ob, &obl) == MJSON_TOK_OBJECT) {
        char dv[16];
        snprintf(s_adSeason.slug, sizeof s_adSeason.slug, "%s", slug);
        mjson_get_string(ob, obl, "$.setting", s_adSeason.setting, (int)sizeof s_adSeason.setting);
        setting_default(json, len, s_adSeason.setting, dv, (int)sizeof dv);
        s_adSeason.def = !(strcmp(dv, "off") == 0 || strcmp(dv, "false") == 0 || strcmp(dv, "0") == 0);
        s_adSeason.there = 1;
        if (test_on())
            fprintf(stderr, "[pitchdecals] %s: the season on the ad boards (setting %s, default %s)\n", slug,
                    s_adSeason.setting[0] ? s_adSeason.setting : "-", s_adSeason.def ? "on" : "off");
    }
    if (mjson_find(json, len, "$.advert_images", &ob, &obl) == MJSON_TOK_ARRAY) {
        int off = 0, ko, kl, vo, vl, vt;
        while ((off = mjson_next(ob, obl, off, &ko, &kl, &vo, &vl, &vt)) != 0 && s_adImages < MAX_AD_IMAGES) {
            AdImage *ai = &s_adImage[s_adImages];
            char image[256] = "", path[1400];
            double n = 0;
            int w = 0, h = 0, c = 0;
            if (vt != MJSON_TOK_OBJECT)
                continue;
            memset(ai, 0, sizeof *ai);
            snprintf(ai->slug, sizeof ai->slug, "%s", slug);
            mjson_get_string(ob + vo, vl, "$.setting", ai->setting, (int)sizeof ai->setting);
            mjson_get_string(ob + vo, vl, "$.choice", ai->choice, (int)sizeof ai->choice);
            mjson_get_string(ob + vo, vl, "$.image", image, (int)sizeof image);
            setting_default(json, len, ai->setting, ai->def, (int)sizeof ai->def);
            if (mjson_get_number(ob + vo, vl, "$.advert", &n) == 0 || n < 1 || n > AD_COUNT || !image[0])
                continue;
            ai->advert = (int32_t)n - 1;
            {
                int still = 0;
                ai->still = mjson_get_bool(ob + vo, vl, "$.still", &still) && still;
            }
            snprintf(path, sizeof path, "%s/%s", dir, image);
            ai->rgba = stbi_load(path, &w, &h, &c, 4);
            if (!ai->rgba || (ai->still ? h != AD_STILL_H || w < 1 || w > AD_STILL_W : w != AD_W || h != AD_H)) {
                fprintf(stderr, "[pitchdecals] %s: %s: %s -- left out\n", slug, image,
                        ai->rgba ? "an ad board's picture is 128x18, a still one 7 high and up to 144 wide" : stbi_failure_reason());
                stbi_image_free(ai->rgba);
                ai->rgba = NULL;
                continue;
            }
            ai->w = w;
            image[0] = 0;
            if (ai->still && mjson_get_string(ob + vo, vl, "$.image_ocs", image, (int)sizeof image) > 0) {
                snprintf(path, sizeof path, "%s/%s", dir, image);
                ai->rgbaOcs = stbi_load(path, &w, &h, &c, 4);
                if (!ai->rgbaOcs || h != AD_STILL_H || w < 1 || w > AD_STILL_W) {
                    fprintf(stderr, "[pitchdecals] %s: %s: %s -- the other picture there too\n", slug, image,
                            ai->rgbaOcs ? "a still board's picture is 7 high and up to 144 wide" : stbi_failure_reason());
                    stbi_image_free(ai->rgbaOcs);
                    ai->rgbaOcs = NULL;
                }
                ai->wOcs = w;
            }
            if (test_on())
                fprintf(stderr, "[pitchdecals] %s: %s (ad board %d, setting %s%s%s)\n", slug, image, (int)n,
                        ai->setting[0] ? ai->setting : "-", ai->choice[0] ? " = " : "", ai->choice);
            s_adImages++;
        }
    }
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
    read_ads(slug, dir, json, len);
    free(json);
}

static void read_all(void)
{
    uint8_t pal[768];
    free_decals();
    free_ads();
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
    if (Moon_OnPitch())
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

static void ad_work_out(void);
static void ad_rest_cover(void);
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
    why = Moon_OnPitch() ? "MOON (its pitch's own benches)" : s_decals ? why_not(pitch) : "no mod's decals";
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
    if (Moon_OnPitch())
        moon_benches();
    else
        benches_work_out(pitch, !why[0]);  /* (the training ground's: before the mod's pictures) */
    ad_work_out();                         /* (the ad boards: where they rest they are the pitch's) */
    ad_rest_cover();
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
static void ad_rest_tile(uint8_t *t, int32_t cell);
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
        ad_rest_tile(t, cell);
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
    if (pitch != 6 || Moon_OnPitch())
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
    if (Moon_OnPitch())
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

/* ---- the ad boards ----
 * "advert_season": { "setting": "season_boards" }
 *   The season on the boards that say '96/'97 (board 1's blue band once, board 2's grey bands six
 *   times): the season being played -- a career's own (World_SeasonYear), else the world's or the
 *   team database's first (World_FirstYear); 96/97 itself changes nothing. The slash and the
 *   apostrophe after it stay where they are, and the numbers are set around them: the first to end
 *   one pixel before the slash, the second to start where the game's does. The digits are the
 *   boards' own (four wide, five tall; the 1 a single stroke, so a number with one is narrower),
 *   each row in the colour the game's row has.
 * "advert_images": [ { "setting": "website_board", "choice": "sensiblesoccer.de", "advert": 3,
 *                      "image": "advert_sensiblesoccer.png" } ]
 *   A board (1-3, left to right) from a 128 x 18 PNG while the setting has that choice (no
 *   "choice": while it is on); alpha 0 leaves the game's pixel. Its colours: the nearest among those
 *   the three boards have.
 *
 * Only where the decals are drawn (why_not: the game's own pitches) and only when the boards are
 * the game's own -- '96/'97 where the game has it, pixel for pixel. In a match and its replays; a
 * recording played from a file (highlights, a saved replay) has no season known: the game's
 * boards there, but for a board from a picture (a decal like any other).
 * SWOS_PITCHDECALS_SEASON=<year>: that season whatever is played; SWOS_PITCHDECALS_ADVERTS=<file.png>:
 * the three boards as they are drawn, written once they are worked out. */
enum { AD_FIELD_W = 29, AD_FIELD_H = 5, AD_FIELDS = 7, AD_SLASH_FROM = 11, AD_SLASH_TO = 19,
       AD_FIRST_ENDS = 10, AD_SECOND_STARTS = 20 };
static const struct { uint8_t advert, x, y; } k_adField[AD_FIELDS] = {
    { 0, 50, 6 }, { 1, 6, 0 }, { 1, 50, 0 }, { 1, 93, 0 }, { 1, 6, 12 }, { 1, 50, 12 }, { 1, 93, 12 },
};
static const char *const k_adYear[AD_FIELD_H] = {        /* '96/'97 as the game has it */
    "#.####.####.....#.#.####.####",
    "#.#..#.#.......#..#.#..#....#",
    "..####.####...#.....####....#",
    ".....#.#..#..#.........#....#",
    "..####.####.#.......####....#",
};
static const char *const k_adDigit[10][AD_FIELD_H] = {
    { "####", "#..#", "#..#", "#..#", "####" }, { "#", "#", "#", "#", "#" },
    { "####", "...#", "####", "#...", "####" }, { "####", "...#", "####", "...#", "####" },
    { "#..#", "#..#", "####", "...#", "...#" }, { "####", "#...", "####", "...#", "####" },
    { "####", "#...", "####", "#..#", "####" }, { "####", "...#", "...#", "...#", "...#" },
    { "####", "#..#", "####", "#..#", "####" }, { "####", "#..#", "####", "...#", "####" },
};
static uint8_t s_ad[AD_COUNT][AD_H][AD_W];     /* the boards as drawn */
static uint8_t s_adOn[AD_COUNT];               /* drawn in the game's place */
/* Where no board moves the pitch has them painted: three places, each its board's first six
 * lines. A board is three bands of six lines, the first and the last the same, so a board that
 * has scrolled through ends as the pitch shows it. */
enum { AD_REST_Y = 90, AD_REST_H = 6 };
static const int16_t k_adRestX[AD_COUNT] = { 112, 272, 432 };
static int16_t s_adRestX[AD_COUNT] = { 112, 272, 432 };          /* where this pitch has them */
static uint8_t s_adGame[AD_COUNT][AD_H][AD_W];                 /* the game's boards, as read */
static uint8_t s_adRest[AD_COUNT][AD_REST_H][AD_W];            /* ours at each place, the pitch's entries */
static uint8_t s_adRestOn[AD_COUNT];
/* A recording played from a file: no season is known for it, so the game's boards -- but a board
 * from a picture is the same there (it says nothing of a season). */
static uint8_t s_adPlain[AD_COUNT][AD_H][AD_W];                /* the game's boards with the pictures only */
static uint8_t s_adPicture[AD_COUNT];                          /* the board is a picture's */
static uint8_t s_adRestPlain[AD_COUNT][AD_REST_H][AD_W];
static uint8_t s_adRestPlainOn[AD_COUNT];
static int32_t s_adRestFile;    /* a recording from a file is played: the pitch's own boards */
/* A still board (a mod's "still" picture): the pitch's board painted over, a line higher than the
 * moving one's six (its top edge), and the board's sprites not drawn at all -- nothing rolls. */
static uint8_t s_adStill[AD_COUNT][AD_STILL_H][AD_STILL_W], s_adStillMask[AD_COUNT][AD_STILL_H][AD_STILL_W];
static uint8_t s_adStillOn[AD_COUNT], s_adStillPlace[AD_COUNT];
static int32_t s_adStillW[AD_COUNT];

/* The OCS / ECS graphics have the match's sixteen colours and no more: the nearest of those, but
 * for the fans' two (10, 11: the teams' colours). */
static uint8_t nearest16(int32_t r, int32_t g, int32_t b)
{
    extern uint16_t _gamePalette[];
    int32_t best = 0, bestD = 0x7FFFFFFF;
    for (int32_t i = 0; i < 16; i++) {
        const uint16_t v = _gamePalette[i];
        const int32_t dr = ((v >> 8) & 15) * 17 - r, dg = ((v >> 4) & 15) * 17 - g, db = (v & 15) * 17 - b;
        const int32_t d = 2 * dr * dr + 4 * dg * dg + 3 * db * db;
        if (i != 10 && i != 11 && d < bestD) {
            bestD = d;
            best = i;
        }
    }
    return (uint8_t)best;
}
static int32_t s_adReady, s_adTold;

extern uint8_t *_spriteGraphicsPtr;
extern uint8_t *_advert1Pointers[8], *_advert2Pointers[8], *_advert3Pointers[8];
extern uint16_t _playHighlightFlag, _replayState;

static const uint8_t *ad_base(int32_t advert, int32_t tile)
{
    return advert == 0 ? _advert1Pointers[tile] : advert == 1 ? _advert2Pointers[tile] : _advert3Pointers[tile];
}

/* The game's three boards, whole (their tiles: a byte a pixel, 16 a line). 0: not there. */
static int32_t ad_read(void)
{
    SpriteGraphics **table = (SpriteGraphics **)_spriteGraphicsPtr;
    if (!table)
        return 0;
    for (int32_t a = 0; a < AD_COUNT; a++)
        for (int32_t t = 0; t < AD_TILES; t++) {
            const SpriteGraphics *gfx = table[AD_FIRST + a * AD_TILES + t];
            const uint8_t *base = ad_base(a, t);
            if (!gfx || !base || gfx->wquads != 1)
                return 0;
            for (int32_t y = 0; y < AD_H; y++)
                memcpy(&s_ad[a][y][t * AD_TILE_W], base + (size_t)y * AD_TILE_W, AD_TILE_W);
        }
    return 1;
}

/* yy/yy+1 as the field's five rows: the game's slash and second apostrophe, the numbers round them. */
static void ad_year_mask(int32_t first, int32_t second, char m[AD_FIELD_H][AD_FIELD_W + 1])
{
    int32_t x;
    for (int32_t r = 0; r < AD_FIELD_H; r++) {
        memset(m[r], '.', AD_FIELD_W);
        m[r][AD_FIELD_W] = '\0';
        memcpy(m[r] + AD_SLASH_FROM, k_adYear[r] + AD_SLASH_FROM, AD_SLASH_TO - AD_SLASH_FROM + 1);
    }
    x = AD_FIRST_ENDS;                          /* the first number, from its last digit leftwards */
    for (int32_t i = 0, d = first % 10; i < 2; i++, d = first / 10 % 10) {
        const int32_t w = (int32_t)strlen(k_adDigit[d][0]);
        for (int32_t r = 0; r < AD_FIELD_H; r++)
            memcpy(m[r] + x - w + 1, k_adDigit[d][r], (size_t)w);
        x -= w + 1;
    }
    m[0][x] = m[1][x] = '#';                    /* its apostrophe, a pixel's gap before it */
    x = AD_SECOND_STARTS;
    for (int32_t i = 0, d = second / 10 % 10; i < 2; i++, d = second % 10) {
        const int32_t w = (int32_t)strlen(k_adDigit[d][0]);
        for (int32_t r = 0; r < AD_FIELD_H; r++)
            memcpy(m[r] + x, k_adDigit[d][r], (size_t)w);
        x += w + 1;
    }
}

/* The season on the boards: its first year. */
static int32_t ad_year(void)
{
    extern uint16_t _gameType;
    extern uint8_t  _seasonPlaying;
    const char *e = getenv("SWOS_PITCHDECALS_SEASON");
    if (e && atoi(e) > 0)
        return atoi(e);
    return _gameType == 4 /* (GAME_TYPE_CAREER) */ ? World_SeasonYear(_seasonPlaying) : World_FirstYear();
}

static int32_t ad_image_on(const AdImage *ai)
{
    if (!ai->setting[0])
        return 1;
    if (ai->choice[0])
        return strcmp(ModApi_Setting(ai->slug, ai->setting, ai->def), ai->choice) == 0;
    return ModApi_SettingInt(ai->slug, ai->setting,
                             !(strcmp(ai->def, "off") == 0 || strcmp(ai->def, "false") == 0 || strcmp(ai->def, "0") == 0)) != 0;
}

static void ad_work_out(void)
{
    uint8_t pal[768], have[256], replaced[AD_COUNT] = { 0, 0, 0 };
    const char *why;
    int32_t year;
    s_adReady = 1;
    s_adTold = 0;
    memset(s_adOn, 0, sizeof s_adOn);
    memset(s_adRestOn, 0, sizeof s_adRestOn);
    memset(s_adRestPlainOn, 0, sizeof s_adRestPlainOn);
    memset(s_adPicture, 0, sizeof s_adPicture);
    memset(s_adStillOn, 0, sizeof s_adStillOn);
    memset(s_adStillPlace, 0, sizeof s_adStillPlace);
    if (!s_adSeason.there && !s_adImages)
        return;
    /* (the training ground has no hoardings: the game's boards are left out of its picture there
     *  -- mod_hooks.c advert_on_training_ground -- and so are a mod's) */
    why = Moon_OnPitch() ? "MOON" : s_pitch == 6 ? "the training ground (no hoardings)" : why_not(s_pitch);
    if (!why[0] && !ad_read()) {
        s_adReady = 0;          /* (the sprites not loaded yet: again at the first board drawn) */
        return;
    }
    memcpy(s_adGame, s_ad, sizeof s_adGame);
    memcpy(s_adPlain, s_ad, sizeof s_adPlain);
    for (int32_t f = 0; f < AD_FIELDS && !why[0]; f++) {       /* the game's own boards? */
        const uint8_t (*b)[AD_W] = s_ad[k_adField[f].advert];
        const int32_t fx = k_adField[f].x, fy = k_adField[f].y;
        const uint8_t bg = b[fy][fx - 1];
        for (int32_t r = 0; r < AD_FIELD_H && !why[0]; r++)
            for (int32_t c = 0; c < AD_FIELD_W; c++)
                if ((b[fy + r][fx + c] != bg) != (k_adYear[r][c] == '#')) {
                    why = "not the game's own ad boards";
                    break;
                }
    }
    if (why[0]) {
        if (test_on())
            fprintf(stderr, "[pitchdecals] ad boards: the game's -- %s\n", why);
        return;
    }
    DosGfx_BuildPalette(4, pal);
    memset(have, 0, sizeof have);
    for (int32_t a = 0; a < AD_COUNT; a++)
        for (int32_t y = 0; y < AD_H; y++)
            for (int32_t x = 0; x < AD_W; x++)
                have[s_ad[a][y][x]] = 1;
    year = ad_year();
    if (s_adSeason.there && year % 100 != 96 &&
        (!s_adSeason.setting[0] || ModApi_SettingInt(s_adSeason.slug, s_adSeason.setting, s_adSeason.def) != 0)) {
        char m[AD_FIELD_H][AD_FIELD_W + 1];
        ad_year_mask(year % 100, (year + 1) % 100, m);
        for (int32_t f = 0; f < AD_FIELDS; f++) {
            uint8_t (*b)[AD_W] = s_ad[k_adField[f].advert];
            const int32_t fx = k_adField[f].x, fy = k_adField[f].y;
            const uint8_t bg = b[fy][fx - 1];
            for (int32_t r = 0; r < AD_FIELD_H; r++) {
                int32_t count[256], ink = -1;       /* the row's own colour: the one most of its pixels have */
                memset(count, 0, sizeof count);
                for (int32_t c = 0; c < AD_FIELD_W; c++) {
                    const uint8_t e = b[fy + r][fx + c];
                    if (e != bg && (++count[e], ink < 0 || count[e] > count[ink]))
                        ink = e;
                }
                for (int32_t c = 0; c < AD_FIELD_W; c++)
                    b[fy + r][fx + c] = m[r][c] == '#' && ink >= 0 ? (uint8_t)ink : bg;
            }
            s_adOn[k_adField[f].advert] = 1;
        }
        if (test_on())
            fprintf(stderr, "[pitchdecals] ad boards: the season '%02d/'%02d\n", (int)(year % 100), (int)((year + 1) % 100));
    }
    for (int32_t i = 0; i < s_adImages; i++) {      /* (after the season: a picture is the whole board) */
        const AdImage *ai = &s_adImage[i];
        if (replaced[ai->advert] || !ad_image_on(ai))
            continue;
        if (ai->still) {            /* the pitch's entries, as a decal's (the whole palette) */
            const int32_t ocs = _gOcsGraphics != 0, own = ocs && ai->rgbaOcs;
            const uint8_t *src = own ? ai->rgbaOcs : ai->rgba;
            const int32_t sw = own ? ai->wOcs : ai->w;
            memset(s_adStillMask[ai->advert], 0, sizeof s_adStillMask[ai->advert]);
            for (int32_t y = 0; y < AD_STILL_H; y++)
                for (int32_t x = 0; x < sw; x++) {
                    const uint8_t *p = src + ((size_t)y * sw + x) * 4;
                    s_adStillMask[ai->advert][y][x] = p[3] >= 128;
                    s_adStill[ai->advert][y][x] = ocs ? nearest16(p[0], p[1], p[2]) : nearest(pal, p[0], p[1], p[2]);
                }
            s_adStillW[ai->advert] = sw;
            replaced[ai->advert] = s_adStillOn[ai->advert] = 1;
            s_adOn[ai->advert] = 0;         /* (not the season's either: the board as the picture has it) */
            if (test_on())
                fprintf(stderr, "[pitchdecals] ad boards: board %d still, from %s's picture\n", (int)ai->advert + 1, ai->slug);
            continue;
        }
        for (int32_t y = 0; y < AD_H; y++)
            for (int32_t x = 0; x < AD_W; x++) {
                const uint8_t *p = ai->rgba + ((size_t)y * AD_W + x) * 4;
                int32_t best = -1, bestD = 0x7FFFFFFF;
                if (p[3] < 128)
                    continue;
                for (int32_t e = 0; e < 256; e++) {
                    const int32_t dr = pal[e * 3] - p[0], dg = pal[e * 3 + 1] - p[1], db = pal[e * 3 + 2] - p[2];
                    const int32_t d = 2 * dr * dr + 4 * dg * dg + 3 * db * db;
                    if (have[e] && d < bestD) {
                        bestD = d;
                        best = e;
                    }
                }
                if (best >= 0)
                    s_ad[ai->advert][y][x] = s_adPlain[ai->advert][y][x] = (uint8_t)best;
            }
        replaced[ai->advert] = s_adOn[ai->advert] = s_adPicture[ai->advert] = 1;
        if (test_on())
            fprintf(stderr, "[pitchdecals] ad boards: board %d from %s's picture\n", (int)ai->advert + 1, ai->slug);
    }
    {
        const char *out = getenv("SWOS_PITCHDECALS_ADVERTS");
        uint8_t *rgb = out && out[0] ? (uint8_t *)malloc((size_t)AD_W * AD_H * AD_COUNT * 3) : NULL;
        if (rgb) {
            for (int32_t a = 0; a < AD_COUNT; a++)
                for (int32_t y = 0; y < AD_H; y++)
                    for (int32_t x = 0; x < AD_W; x++)
                        memcpy(rgb + (((size_t)a * AD_H + y) * AD_W + x) * 3, pal + s_ad[a][y][x] * 3, 3);
            stbi_write_png(out, AD_W, AD_H * AD_COUNT, 3, rgb, AD_W * 3);
            free(rgb);
        }
    }
}

/* The boards painted on the pitch: ours there too. A place is taken only where the pitch has the
 * game's own board, pixel for pixel (one pitch entry for each of the sprite's); ours then in the
 * pitch's entries. */
static void ad_rest_cover(void)
{
    int16_t map[256];
    uint8_t placeOk[AD_COUNT];
    if (!s_adReady)
        return;
    for (int32_t i = 0; i < 256; i++)
        map[i] = -1;
    for (int32_t p = 0; p < AD_COUNT; p++) {        /* the sprites' entries as the pitch has them */
        int32_t same = 0;
        /* (the OCS / ECS pitches have the middle board a pixel further right than the PC's) */
        for (int32_t dx = 0; dx <= 1 && !same; dx++) {
            int16_t m[256];
            memcpy(m, map, sizeof m);
            same = 1;
            for (int32_t y = 0; y < AD_REST_H && same; y++)
                for (int32_t x = 0; x < AD_W && same; x++) {
                    const uint8_t sp = s_adGame[p][y][x];
                    const int32_t e = engine_px(k_adRestX[p] + dx + x, AD_REST_Y + y);
                    if (e < 0 || (m[sp] >= 0 && m[sp] != e))
                        same = 0;
                    else
                        m[sp] = (int16_t)e;
                }
            if (same) {
                memcpy(map, m, sizeof map);
                s_adRestX[p] = (int16_t)(k_adRestX[p] + dx);
            }
        }
        placeOk[p] = (uint8_t)same;
    }
    for (int32_t p = 0; p < AD_COUNT; p++)
        if (s_adStillOn[p] && placeOk[p]) {
            s_adStillPlace[p] = 1;
            for (int32_t x = s_adRestX[p] / TILE; x <= (s_adRestX[p] + s_adStillW[p] - 1) / TILE; x++)
                for (int32_t y = (AD_REST_Y - 1) / TILE; y <= (AD_REST_Y + AD_REST_H - 1) / TILE; y++)
                    s_cover[y * COLS + x] = 1;
            s_on = 1;
        }
    for (int32_t v = 0; v < 2; v++) {               /* the match's, then a file's (the pictures only) */
        const uint8_t (*src)[AD_H][AD_W] = v ? s_adPlain : s_ad;
        const uint8_t *on = v ? s_adPicture : s_adOn;
        uint8_t (*dst)[AD_REST_H][AD_W] = v ? s_adRestPlain : s_adRest;
        uint8_t *dstOn = v ? s_adRestPlainOn : s_adRestOn;
        for (int32_t p = 0; p < AD_COUNT; p++) {
            int32_t differs = 0;        /* (the left board's season is in its middle band: not here) */
            if (!placeOk[p] || !on[p] || s_adStillOn[p]) {
                dstOn[p] = 0;
                continue;
            }
            for (int32_t y = 0; y < AD_REST_H; y++)
                for (int32_t x = 0; x < AD_W; x++) {
                    const uint8_t e = src[p][y][x];
                    dst[p][y][x] = map[e] >= 0 ? (uint8_t)map[e] : e;
                    differs |= dst[p][y][x] != engine_px(s_adRestX[p] + x, AD_REST_Y + y);
                }
            if (!(dstOn[p] = (uint8_t)differs))
                continue;
            for (int32_t x = s_adRestX[p] / TILE; x <= (s_adRestX[p] + AD_W - 1) / TILE; x++)
                for (int32_t y = AD_REST_Y / TILE; y <= (AD_REST_Y + AD_REST_H - 1) / TILE; y++)
                    s_cover[y * COLS + x] = 1;
            s_on = 1;
        }
    }
    if (test_on())
        fprintf(stderr, "[pitchdecals] ad boards on the pitch: left %s, middle %s, right %s\n",
                s_adStillPlace[0] ? "still" : s_adRestOn[0] ? "ours" : "the game's",
                s_adStillPlace[1] ? "still" : s_adRestOn[1] ? "ours" : "the game's",
                s_adStillPlace[2] ? "still" : s_adRestOn[2] ? "ours" : "the game's");
}

static void ad_rest_tile(uint8_t *t, int32_t cell)
{
    const int32_t x0 = (cell % COLS) * TILE, y0 = (cell / COLS) * TILE;
    const uint8_t (*rest)[AD_REST_H][AD_W] = s_adRestFile ? s_adRestPlain : s_adRest;
    const uint8_t *on = s_adRestFile ? s_adRestPlainOn : s_adRestOn;
    if (y0 + TILE <= AD_REST_Y - 1 || y0 >= AD_REST_Y + AD_REST_H)
        return;
    for (int32_t p = 0; p < AD_COUNT; p++) {
        if (s_adStillPlace[p] && x0 + TILE > s_adRestX[p] && x0 < s_adRestX[p] + s_adStillW[p])
            for (int32_t y = 0; y < TILE; y++)
                for (int32_t x = 0; x < TILE; x++) {
                    const int32_t ax = x0 + x - s_adRestX[p], ay = y0 + y - (AD_REST_Y - 1);
                    if (ax >= 0 && ax < s_adStillW[p] && ay >= 0 && ay < AD_STILL_H && s_adStillMask[p][ay][ax])
                        t[y * TILE + x] = s_adStill[p][ay][ax];
                }
        if (!on[p] || x0 + TILE <= s_adRestX[p] || x0 >= s_adRestX[p] + AD_W)
            continue;
        for (int32_t y = 0; y < TILE; y++)
            for (int32_t x = 0; x < TILE; x++) {
                const int32_t ax = x0 + x - s_adRestX[p], ay = y0 + y - AD_REST_Y;
                if (ax >= 0 && ax < AD_W && ay >= 0 && ay < AD_REST_H)
                    t[y * TILE + x] = rest[p][ay][ax];
            }
    }
}

/* A recording played from a file keeps its boards, on the pitch too -- and the highlights after a
 * match play on the pitch the match had: the cells again when that changes. */
static void ad_rest_file(void)
{
    const int32_t file = _playHighlightFlag != 0;
    if (file == s_adRestFile)
        return;
    s_adRestFile = file;
    for (int32_t p = 0; p < AD_COUNT; p++)
        if (s_adRestOn[p] || s_adRestPlainOn[p])
            for (int32_t x = s_adRestX[p] / TILE; x <= (s_adRestX[p] + AD_W - 1) / TILE; x++)
                for (int32_t y = AD_REST_Y / TILE; y <= (AD_REST_Y + AD_REST_H - 1) / TILE; y++)
                    s_key[y * COLS + x] = NULL;
    if (test_on())
        fprintf(stderr, "[pitchdecals] ad boards on the pitch: %s\n", file ? "a recording from a file -- the pictures only, no season" : "the match's again");
}

/* An ad board's tile `image` drawn at the frame's (sx, sy), as the engine has it cut now (its
 * lines shown, its scroll): 1 when ours was drawn in its place. While a recording from a file is
 * played only a picture's board: no season is known for it. */
static int32_t advert_instead(uint16_t image, const struct SpriteGraphics *gfx, int32_t sx, int32_t sy)
{
    int32_t a, tile, line, n, file, w = 0, h = 0, stride = 0;
    const uint8_t *base;
    uint8_t *frame;
    if (image < AD_FIRST || image >= AD_FIRST + AD_COUNT * AD_TILES)
        return 0;
    if (!s_adReady) {           /* (not there when the pitch was worked out: the pitch again, with them) */
        s_ready = 0;
        work_out();
        if (!s_adReady)
            return 0;
    }
    a = (image - AD_FIRST) / AD_TILES;
    tile = (image - AD_FIRST) % AD_TILES;
    if (s_adStillOn[a])
        return s_adStillPlace[a];           /* (a still board: nothing rolls over it) */
    file = _playHighlightFlag != 0;      /* (no season known for it: the pictures only) */
    if (file ? !s_adPicture[a] : !s_adOn[a])
        return 0;
    if (!gfx)
        gfx = ((SpriteGraphics **)_spriteGraphicsPtr)[image];
    base = ad_base(a, tile);
    line = gfx && base && gfx->sprData >= base && (gfx->sprData - base) % AD_TILE_W == 0
         ? (int32_t)((gfx->sprData - base) / AD_TILE_W) : -1;
    n = gfx ? gfx->nlines : 0;
    frame = line >= 0 && n >= 1 && line + n <= AD_H ? ModApi_FigureFrame(&stride, sx, sy, AD_TILE_W, n) : NULL;
    if (test_on() && s_adTold != (frame ? 1 : 2) + file * 2) {     /* (once each way a match) */
        s_adTold = (frame ? 1 : 2) + file * 2;
        fprintf(stderr, "[pitchdecals] ad boards%s: board %d %s (line %d, %d lines%s)\n", file ? ", a recording from a file" : "", (int)a + 1,
                frame ? "drawn in the game's place" : "left to the game", (int)line, (int)n,
                _replayState ? ", a replay" : "");
    }
    ModApi_ScreenSize(&w, &h);
    if (!frame)
        return 0;
    for (int32_t y = 0; y < n; y++) {
        const int32_t fy = sy + y;
        if (fy < 0 || fy >= h)
            continue;
        for (int32_t x = 0; x < AD_TILE_W; x++) {
            const int32_t fx = sx + x;
            if (fx >= 0 && fx < w)
                frame[(size_t)fy * stride + fx] = (file ? s_adPlain : s_ad)[a][line + y][tile * AD_TILE_W + x];
        }
    }
    return 1;
}

/* ---- the hooks ---- */

static void pitch_dropped(void)
{
    s_ready = 0;
    s_adReady = 0;
    s_dosPitch = 0;
    s_read = 0;             /* (the mods and their settings may have changed since the last match) */
}

static void pitch_loaded(const char *dir, int32_t pitchNumber)
{
    (void)dir;
    s_dosPitch = pitchNumber;
    s_ready = 0;
    s_adReady = 0;
    s_adTold = 0;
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
    if (Moon_OnPitch())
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
    ad_rest_file();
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
    if (advert_instead((uint16_t)sprite->imageIndex, gfx, *x + _menu_draw_x_offset, *y))
        return 1;
    return front_instead((uint16_t)sprite->imageIndex, *x + _menu_draw_x_offset, *y);
}

static int32_t replay_sprite_draw(uint16_t image, int16_t left, int16_t top, int16_t sx, int16_t sy)
{
    (void)left;
    (void)top;
    if (advert_instead(image, NULL, sx, sy))
        return 1;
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
