#!/usr/bin/env python3
"""The menu backgrounds for the original Xbox: their middle 1152x864.

bin/data/backgrounds/*.png are 7680x2160 -- 66 MB once decoded, more than the Xbox has
(64 MB in all). menu_backgrounds.c shows them pixel for pixel from their centre at the
picture's 3X and scaled down with the picture below it; the Xbox shows the picture at 1X,
so only the middle 3 x 362 x 272 (1086 x 816) is ever seen. This keeps 1152 x 864 of it.

    python3 scripts/ogxbox_backgrounds.py <staged folder>/data/backgrounds
"""
import sys
from PIL import Image

W, H = 1152, 864
for name in ("amiga.png", "pc.png"):
    path = f"{sys.argv[1]}/{name}"
    im = Image.open(path)
    if im.size == (W, H):
        continue
    x, y = (im.width - W) // 2, (im.height - H) // 2
    im.crop((x, y, x + W, y + H)).save(path, optimize=True)
    print(f"{path}: {im.width}x{im.height} -> {W}x{H}")
