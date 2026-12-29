/* How the game's picture fits a full screen, for the game (main.c, platform_sdl.c) and for the
 * setup, which picks [video] scaling with it. Plain C, no other header. */
#ifndef PICTURE_FIT_H
#define PICTURE_FIT_H

enum {
    kPictureW = 336, kPictureH = 272,   /* the game's own picture (display.h SCREEN_WIDTH, SCREEN_HEIGHT) */
    kPictureMaxW = 672,                 /* the pitch's width (PITCH_VIEW_MAX_WIDTH) */
    kCropColumns = 4, kCropRows = 2     /* what SHARP PIXELS may cut off, in the picture's pixels */
};

/* The widescreen width for a display of dw x dh; *aspect (optional): before the display's own cap. */
static inline int PictureFit_WideWidth(int dw, int dh, int *aspect)
{
    int w = (int)((long)kPictureH * dw / (dh > 0 ? dh : 1));
    w = (w + 1) & ~1;                   /* round up to even */
    if (aspect)
        *aspect = w;
    if (w > dw)           w = dw & ~1;
    if (w < kPictureW)    w = kPictureW;
    if (w > kPictureMaxW) w = kPictureMaxW;
    return w;
}

/* The whole number of times lw x lh is shown on ow x oh (at least as large): the most that fits, or
 * the next one when that cuts off no more than kCropColumns and kCropRows and `crop` allows it. */
static inline int PictureFit_Multiple(int lw, int lh, int ow, int oh, int crop)
{
    const int fit = ow / lw < oh / lh ? ow / lw : oh / lh;
    const int n = fit + 1;
    return crop && lw * n - ow <= kCropColumns * n && lh * n - oh <= kCropRows * n ? n : fit;
}

/* 1: the picture at a whole multiple fills a full screen of dw x dh, no border of a pixel of it left. */
static inline int PictureFit_SharpFills(int dw, int dh, int wide)
{
    const int w = wide ? PictureFit_WideWidth(dw, dh, 0) : kPictureW;
    int n;
    if (dw < w || dh < kPictureH)
        return 0;
    n = PictureFit_Multiple(w, kPictureH, dw, dh, wide);
    return dw - w * n < 2 * n && dh - kPictureH * n < 2 * n;
}

#endif
