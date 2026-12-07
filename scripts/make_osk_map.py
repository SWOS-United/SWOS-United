#!/usr/bin/env python3
"""make_osk_map.py -- the on-screen keyboard's picture and keys (src/osk_map.inc).

    scripts/make_osk_map.py

The keyboard is Redhair's picture of a PC keyboard, scripts/osk_keyboard.png (540x220): its main
block, from the digits' row to the space bar's -- the function keys, the arrows and the number pad
have no room beside it in a menu 320 wide. Edit that file and run this again; commit both.

What the picture's colours are here (any other counts as the nearest of them):

    black (0,0,0)          between the keys: nothing, the panel shows
    grey (34,34,34)        a key's face (and the keyboard's body, which is left out)
    dark (17,17,17)        a legend's drop shadow, the step beside CAPS LOCK
    light (200,200,200)    a legend
    mid (68,68,68)         the shadow under a key

A key is one connected patch that is not black and has a face; the body is the patch that reaches
the picture's edge. The keys must stay apart, as many as now and in the same order (KEYS below):
they are named in reading order. What else stands between them (the step beside CAPS LOCK) is drawn
as it is. The keys that type a character are drawn without the picture's legend in the game
(src/osk.c puts the character they type there itself).
"""
import os
import sys

from PIL import Image

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(REPO, "scripts", "osk_keyboard.png")
OUT = os.path.join(REPO, "src", "osk_map.inc")
BLOCK = (0, 84, 350, 196)       # where the main block is looked for (left, top, right, bottom)

COLOURS = [(0, 0, 0), (200, 200, 200), (34, 34, 34), (68, 68, 68), (17, 17, 17)]   # ' ', 1, 2, 3, 4

# Reading order, row by row: what a key types plain and with SHIFT, or a name for a key that
# does something else.
ROWS = [
    [("`", "~"), ("1", "!"), ("2", "@"), ("3", "#"), ("4", "$"), ("5", "%"), ("6", "^"), ("7", "&"),
     ("8", "*"), ("9", "("), ("0", ")"), ("-", "_"), ("=", "+"), "BACKSPACE"],
    ["TAB"] + [(c, c.upper()) for c in "qwertyuiop"] + [("[", "{"), ("]", "}"), ("\\", "|")],
    ["CAPS"] + [(c, c.upper()) for c in "asdfghjkl"] + [(";", ":"), ("'", '"'), "ENTER"],
    ["SHIFT"] + [(c, c.upper()) for c in "zxcvbnm"] + [(",", "<"), (".", ">"), ("/", "?"), "SHIFT"],
    ["CTRL", "ALT", "SPACE", "ALT", "CTRL"],
]


def classes(im):
    near = lambda c: min(range(5), key=lambda k: sum((a - b) ** 2 for a, b in zip(c, COLOURS[k])))
    w, h = im.size
    return [[near(im.getpixel((x, y))) for x in range(w)] for y in range(h)]


def patches(px):
    """Connected patches of what is not black: (y0, x0, x1, y1, cells)."""
    h, w = len(px), len(px[0])
    seen = [[False] * w for _ in range(h)]
    found = []
    for y in range(h):
        for x in range(w):
            if not px[y][x] or seen[y][x]:
                continue
            todo, cells = [(x, y)], []
            seen[y][x] = True
            while todo:
                cx, cy = todo.pop()
                cells.append((cx, cy))
                for nx, ny in ((cx + 1, cy), (cx - 1, cy), (cx, cy + 1), (cx, cy - 1)):
                    if 0 <= nx < w and 0 <= ny < h and px[ny][nx] and not seen[ny][nx]:
                        seen[ny][nx] = True
                        todo.append((nx, ny))
            xs, ys = [c[0] for c in cells], [c[1] for c in cells]
            found.append((min(ys), min(xs), max(xs), max(ys), cells))
    return found


def main():
    im = Image.open(SRC).convert("RGB")
    px = classes(im)
    h, w = len(px), len(px[0])
    inside = lambda p: BLOCK[0] <= p[1] and p[2] < BLOCK[2] and BLOCK[1] <= p[0] and p[3] < BLOCK[3]
    parts = [p for p in patches(px) if inside(p) and not (p[1] == 0 or p[0] == 0 or p[2] == w - 1 or p[3] == h - 1)]
    keys = [p for p in parts if any(px[y][x] == 2 for x, y in p[4]) and p[2] - p[1] >= 9 and p[3] - p[0] >= 9]
    # reading order: the rows by their top (a key's top within 4 of its row's), then left to right
    keys.sort(key=lambda p: p[0])
    rows, last = [], None
    for p in keys:
        if last is None or p[0] - last > 4:
            rows.append([])
        rows[-1].append(p)
        last = p[0]
    for r in rows:
        r.sort(key=lambda p: p[1])
    if [len(r) for r in rows] != [len(r) for r in ROWS]:
        sys.exit("make_osk_map: the picture's rows have %s keys, named are %s"
                 % ([len(r) for r in rows], [len(r) for r in ROWS]))
    keys = [p for r in rows for p in r]
    names = [k for row in ROWS for k in row]
    x0 = min(p[1] for p in parts)
    y0 = min(p[0] for p in parts)
    mw = max(p[2] for p in parts) - x0 + 1
    mh = max(p[3] for p in parts) - y0 + 1
    out = [[0] * mw for _ in range(mh)]
    for p in parts:
        for x, y in p[4]:
            out[y - y0][x - x0] = px[y][x]
    with open(OUT, "w", newline="\n") as f:
        f.write("/* The on-screen keyboard's picture and keys: scripts/make_osk_map.py writes this\n"
                " * from scripts/osk_keyboard.png. */\n")
        f.write("enum { kMapW = %d, kMapH = %d, kKeys = %d };\n" % (mw, mh, len(keys)))
        f.write("/* '1' a legend, '2' a key's face, '3' the shadow under a key, '4' a legend's shadow, ' ' nothing */\n")
        f.write("static const char kMap[kMapH][kMapW + 1] = {\n")
        for row in out:
            f.write('    "%s",\n' % "".join(" 1234"[v] for v in row))
        f.write("};\n")
        f.write("/* x, y, w, h in the picture; what it types plain and with SHIFT, or what it does */\n")
        f.write("static const OskKey kKey[kKeys] = {\n")
        for (ky0, kx0, kx1, ky1, cells), name in zip(keys, names):
            if isinstance(name, tuple):
                esc = lambda c: "'\\%s'" % c if c in "'\\" else "'%s'" % c
                what = "%s, %s, OSK_CHAR" % (esc(name[0]), esc(name[1]))
            else:
                what = "0, 0, OSK_%s" % name
            f.write("    { %3d, %2d, %2d, %2d, %s },\n" % (kx0 - x0, ky0 - y0, kx1 - kx0 + 1, ky1 - ky0 + 1, what))
        f.write("};\n")
        f.write("/* the keys of each row, left to right */\n")
        at, idx = 0, []
        for row in ROWS:
            idx.append(list(range(at, at + len(row))))
            at += len(row)
        f.write("enum { kRows = %d, kRowMax = %d };\n" % (len(idx), max(len(r) for r in idx)))
        f.write("static const int16_t kRow[kRows][kRowMax + 1] = {\n")
        for r in idx:
            f.write("    { %s, -1 },\n" % ", ".join(str(k) for k in r))
        f.write("};\n")
    print("  -> src/osk_map.inc (%d keys, %dx%d)" % (len(keys), mw, mh))


if __name__ == "__main__":
    main()
