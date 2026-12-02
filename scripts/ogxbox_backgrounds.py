#!/usr/bin/env python3
"""The menu backgrounds for the original Xbox: their middle 1152x864, halved to 576x432.

bin/data/backgrounds/*.png are 7680x2160 -- 66 MB once decoded, more than the Xbox has
(64 MB in all). menu_backgrounds.c shows them pixel for pixel from their centre at the
picture's 3X and scaled down with the picture below it; the Xbox shows the picture at 1X,
so only the middle 3 x 362 x 272 (1086 x 816) is ever seen. This keeps 1152 x 864 of it --
and halves that: the Xbox's menu picture is 484 x 272 at most, and backdrop_small
(platform_sdl.c) scales the background to cover it either way, so 576 x 432 shows the same
and takes 1 MB decoded instead of 4 (the Xbox ran out of memory, 2026-12-02).

    python3 scripts/ogxbox_backgrounds.py <staged folder>/data/backgrounds
"""
import sys
from PIL import Image

W, H = 1152, 864
for name in ("amiga.png", "pc.png"):
    path = f"{sys.argv[1]}/{name}"
    im = Image.open(path)
    if im.size == (W // 2, H // 2):
        continue
    if im.size != (W, H):
        x, y = (im.width - W) // 2, (im.height - H) // 2
        im = im.crop((x, y, x + W, y + H))
    size = im.size
    im.resize((W // 2, H // 2), Image.LANCZOS).save(path, optimize=True)
    print(f"{path}: {size[0]}x{size[1]} -> {W // 2}x{H // 2}")
