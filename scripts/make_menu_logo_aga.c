/* make_menu_logo_aga.c -- the Amiga main menu's logo, SWOS United's (Playa, 2026-12-28), for the
 * data setup to draw into the AGA MENUS2 picture (tools/swosdata kAgaPatches) where the game's
 * "Sensible World of Soccer" stands: sprite 224 (MENU_LOGO_SPRITE), the 128x90 at its top left.
 *
 *   make_menu_logo_aga <logo.png> <menupal.bin> <out.bmp> <preview.png> [colours]
 *
 * colours: 256 (the AGA build, grafs_aga/MENUS2) or 16 (the OCS/ECS build, grafs/MENUS2: the
 * menu palette's first 16, the original's own).
 *
 * logo.png: the PC main menu's pixel logo (bin/mods/menus2020/grafs_united/logo.png, 128 columns
 * once its clear edge is trimmed), put in 1:1, on the rectangle's middle. menupal.bin: the AGA menu
 * palette (src/swos_globals.c _menuPalette[256], 12-bit, as 768 bytes of 8-bit RGB: the colours the
 * Amiga shows). A pixel half clear or more is index 0 (the sprite's clear); black is 3, never 0. The
 * logo's greys take the palette's neutral greys only -- by RGB alone its silver would take the
 * menu palette's pinkish browns -- and its colours the nearest of the rest.
 * out.bmp: 128x90, 8 bits, the menu palette (scripts/make_menu_logo_aga.sh). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

enum { W = 128, H = 90 };
static double pr[256], pg[256], pb[256];
static int s_colours = 256;

static int is_grey(double r, double g, double b, double tol)
{
    return fmax(r, fmax(g, b)) - fmin(r, fmin(g, b)) <= tol;
}

static int nearest(double r, double g, double b)
{
    const int grey = is_grey(r, g, b, 40);
    int best = 3; double bd = 1e30;
    for (int i = 1; i < s_colours; i++) {
        /* (the 16 colours' greys are a little blue: 0xAAB, 0x667, 0x445, 0x102) */
        if (grey != is_grey(pr[i], pg[i], pb[i], s_colours == 16 ? 40 : 12))
            continue;
        /* the 16 colours' blues (11, 13) for a blue pixel only (the O): the fades of the other
         * letters into their white came out light blue (Playa, 2026-12-28) */
        if (s_colours == 16 && (i == 11 || i == 13) && !(b > r + 40 && b > g + 40))
            continue;
        double dr = r - pr[i], dg = g - pg[i], db = b - pb[i];
        double rm = (r + pr[i]) / 2, d = (2 + rm / 256) * dr * dr + 4 * dg * dg + (2 + (255 - rm) / 256) * db * db;
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

/* The 16 colours, SWOS's letters (the logo's upper half): each coloured pixel its letter's own colour
 * -- red, yellow, blue or green, by its hue -- and no shade between (Playa, 2026-12-28: the fades into
 * the white came out orange, yellow and light blue). Greys stay greys. */
static int swos_letter_pen(double r, double g, double b)
{
    double mx = fmax(r, fmax(g, b)), mn = fmin(r, fmin(g, b)), hue;
    if (mx == r)      hue = fmod(60 * (g - b) / (mx - mn) + 360, 360);
    else if (mx == g) hue = 60 * (b - r) / (mx - mn) + 120;
    else              hue = 60 * (r - g) / (mx - mn) + 240;
    if (hue < 30 || hue >= 300) return 10;      /* red */
    if (hue < 90)  return 15;                   /* yellow */
    if (hue < 180) return 14;                   /* green */
    return 11;                                  /* blue */
}

/* The 16 colours, UNITED (the lower half): a reddish pixel -- the pink between a letter's white and
 * its red edge -- among the reds and the orange only; by RGB alone the N's pinks took yellow and grey
 * (Playa, 2026-12-28: orange, as the rest of that edge). */
static int nearest_warm(double r, double g, double b)
{
    static const int warm[] = { 4, 5, 6, 10, 12 };
    int best = 10; double bd = 1e30;
    for (int k = 0; k < 5; k++) {
        const int i = warm[k];
        double dr = r - pr[i], dg = g - pg[i], db = b - pb[i], d = 2 * dr * dr + 4 * dg * dg + 3 * db * db;
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

static void put16(FILE *f, unsigned v) { fputc(v & 255, f); fputc(v >> 8, f); }
static void put32(FILE *f, unsigned v) { put16(f, v & 0xFFFF); put16(f, v >> 16); }

int main(int argc, char **argv)
{
    if (argc != 5 && argc != 6) {
        fprintf(stderr, "usage: make_menu_logo_aga logo.png menupal.bin out.bmp preview.png [256|16]\n");
        return 2;
    }
    if (argc == 6)
        s_colours = atoi(argv[5]) == 16 ? 16 : 256;
    int w, h, n;
    unsigned char *src = stbi_load(argv[1], &w, &h, &n, 4);
    if (!src) { fprintf(stderr, "%s: cannot read\n", argv[1]); return 1; }
    unsigned char pal[768];
    FILE *f = fopen(argv[2], "rb");
    if (!f || fread(pal, 1, 768, f) != 768) { fprintf(stderr, "%s: not 768 bytes\n", argv[2]); return 1; }
    fclose(f);
    for (int i = 0; i < 256; i++) { pr[i] = pal[i * 3]; pg[i] = pal[i * 3 + 1]; pb[i] = pal[i * 3 + 2]; }

    int x0 = w, x1 = -1, y0 = h, y1 = -1;       /* the logo without its clear edge */
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            if (src[(y * w + x) * 4 + 3] >= 128) {
                if (x < x0) x0 = x; if (x > x1) x1 = x;
                if (y < y0) y0 = y; if (y > y1) y1 = y;
            }
    const int lw = x1 - x0 + 1, lh = y1 - y0 + 1;
    if (lw > W || lh > H) { fprintf(stderr, "logo %dx%d does not fit %dx%d\n", lw, lh, W, H); return 1; }
    const int ox = (W - lw) / 2, oy = (H - lh) / 2;

    static unsigned char px[W * H];
    memset(px, 0, sizeof px);
    for (int y = 0; y < lh; y++)
        for (int x = 0; x < lw; x++) {
            const unsigned char *p = src + ((y0 + y) * w + x0 + x) * 4;
            if (p[3] < 128)
                continue;
            if (s_colours == 16 && y < lh / 2 && !is_grey(p[0], p[1], p[2], 40))
                px[(oy + y) * W + ox + x] = (unsigned char)swos_letter_pen(p[0], p[1], p[2]);
            else if (s_colours == 16 && y >= lh / 2 && p[0] - fmax(p[1], p[2]) >= 25)
                px[(oy + y) * W + ox + x] = (unsigned char)nearest_warm(p[0], p[1], p[2]);
            else
                px[(oy + y) * W + ox + x] = (unsigned char)nearest(p[0], p[1], p[2]);
        }

    f = fopen(argv[3], "wb");
    if (!f) { fprintf(stderr, "%s: cannot write\n", argv[3]); return 1; }
    const unsigned off = 14 + 40 + 1024;
    fputc('B', f); fputc('M', f); put32(f, off + W * H); put32(f, 0); put32(f, off);
    put32(f, 40); put32(f, W); put32(f, H); put16(f, 1); put16(f, 8); put32(f, 0); put32(f, W * H);
    put32(f, 2835); put32(f, 2835); put32(f, 256); put32(f, 0);
    for (int i = 0; i < 256; i++) { fputc(pal[i * 3 + 2], f); fputc(pal[i * 3 + 1], f); fputc(pal[i * 3], f); fputc(0, f); }
    for (int y = H - 1; y >= 0; y--)                /* (W is a multiple of 4: no row padding) */
        fwrite(px + y * W, 1, W, f);
    fclose(f);

    const int k = 4;                                /* the preview, 4x, on the menus' dark blue */
    unsigned char *rgb = malloc(W * k * H * k * 3);
    for (int y = 0; y < H * k; y++)
        for (int x = 0; x < W * k; x++)
            memcpy(rgb + (y * W * k + x) * 3, pal + px[(y / k) * W + x / k] * 3, 3);
    stbi_write_png(argv[4], W * k, H * k, 3, rgb, W * k * 3);
    printf("%s: the logo %dx%d at %d,%d of %dx%d\n", argv[3], lw, lh, ox, oy, W, H);
    return 0;
}
