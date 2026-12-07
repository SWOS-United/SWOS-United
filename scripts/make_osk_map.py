#!/usr/bin/env python3
"""make_osk_map.py -- the on-screen keyboard's picture and keys (src/osk_map.inc).

    scripts/make_osk_map.py                      from the picture in pixmaps.txt
    scripts/make_osk_map.py --export-png FILE    the picture as a PNG to edit, nothing else
    scripts/make_osk_map.py --png FILE           from an edited PNG (151x56, the four colours below)

The keyboard is the one REPLAY CONTROLS shows (SWOS 2020's replay_controls_300x56_1x1_map, in
bin/mods/menus2020/pixmaps.txt): its main block, the first 151 columns. That picture has the keys
the replay viewer uses lit (I, P, CTRL); here every key is drawn alike -- 1 the outline and the
legend, 2 the face, 3 the shadow, 0 nothing -- and src/osk.c colours them by what is chosen.

An edited PNG keeps the four colours of the export: magenta nothing, grey (102,102,119) the outline
and the legend, purple (34,0,68) the face, dark grey (68,68,85) the shadow; any other colour counts
as the nearest of them. The keys must stay apart (a column or row of magenta between them) and as
many as now, in the same order. The keys that type a character are drawn without the picture's
legend in the game (src/osk.c puts the character there itself): what is drawn on them shows only on
a screen too narrow for the large keyboard.

Each key is one connected patch of the picture: its box is found here, and the keys are named in
reading order (KEYS below). Run again if the picture changes, and commit what it writes.
"""
import os
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(REPO, "bin", "mods", "menus2020", "pixmaps.txt")
OUT = os.path.join(REPO, "src", "osk_map.inc")
NAME, W, H = "replay_controls_300x56_1x1_map", 151, 56

# Reading order, row by row: what a key types plain and with SHIFT, or a name for a key that
# does something else. ENTER is one L-shaped key, met in the second row.
ROWS = [
    [("`", "~"), ("1", "!"), ("2", "@"), ("3", "#"), ("4", "$"), ("5", "%"), ("6", "^"), ("7", "&"),
     ("8", "*"), ("9", "("), ("0", ")"), ("-", "_"), ("=", "+"), ("\\", "|"), "BACKSPACE"],
    ["TAB"] + [(c, c.upper()) for c in "qwertyuiop"] + [("[", "{"), ("]", "}"), "ENTER"],
    ["CAPS"] + [(c, c.upper()) for c in "asdfghjkl"] + [(";", ":"), ("'", '"')],
    ["SHIFT"] + [(c, c.upper()) for c in "zxcvbnm"] + [(",", "<"), (".", ">"), ("/", "?"), "SHIFT"],
    ["CTRL", "ALT", "SPACE", "ALTGR", "CTRL"],
]


def read_map():
    lines = open(SRC, encoding="ascii").read().split("\n")
    at = max(i for i, l in enumerate(lines) if l.startswith(NAME + " "))
    rows = [l[:W].ljust(W, "0") for l in lines[at + 1:at + 1 + H]]
    return [[0 if c in "0." else int(c, 16) for c in row] for row in rows]


def patches(px):
    """Connected patches of what is drawn: (y0, x0, x1, y1, pixels), in reading order."""
    seen = [[False] * W for _ in range(H)]
    found = []
    for y in range(H):
        for x in range(W):
            if not px[y][x] or seen[y][x]:
                continue
            todo, cells = [(x, y)], []
            seen[y][x] = True
            while todo:
                cx, cy = todo.pop()
                cells.append((cx, cy))
                for nx, ny in ((cx + 1, cy), (cx - 1, cy), (cx, cy + 1), (cx, cy - 1)):
                    if 0 <= nx < W and 0 <= ny < H and px[ny][nx] and not seen[ny][nx]:
                        seen[ny][nx] = True
                        todo.append((nx, ny))
            xs, ys = [c[0] for c in cells], [c[1] for c in cells]
            found.append((min(ys), min(xs), max(xs), max(ys), cells))
    return sorted(found, key=lambda p: (p[0], p[1]))


PNG_COLOURS = [(255, 0, 255), (102, 102, 119), (34, 0, 68), (68, 68, 85)]     # nothing, outline, face, shadow


def normalised(px):
    """Every key drawn alike: 0 nothing, 1 outline and legend, 2 face, 3 shadow."""
    out = [[0] * W for _ in range(H)]
    for y0, x0, x1, y1, cells in patches(px):
        # A key: its outline and legend (7, or 2 where lit), its face 8, its shadow under it (9 --
        # and under a lit key 7: the last two rows of the patch are the shadow either way).
        lit = any(px[y][x] == 2 for x, y in cells)
        for x, y in cells:
            v = px[y][x]
            below = [c for c in cells if c[0] == x and c[1] > y]
            shadow = v == 9 or (lit and v == 7 and len(below) == 0 and y == y1) or \
                (lit and v in (7, 2) and y == y1 - 1 and (x == x0 or x == x1))
            if lit and y == y1 - 1 and x0 < x < x1:
                shadow = False              # (a lit key's bottom outline)
            out[y][x] = 3 if shadow else 2 if v == 8 else 1
    return out


def read_png(path):
    from PIL import Image
    im = Image.open(path).convert("RGB")
    if im.size != (W, H):
        sys.exit("make_osk_map: %s is %dx%d, not %dx%d" % (path, im.size[0], im.size[1], W, H))
    near = lambda c: min(range(4), key=lambda k: sum((a - b) ** 2 for a, b in zip(c, PNG_COLOURS[k])))
    return [[near(im.getpixel((x, y))) for x in range(W)] for y in range(H)]


def main():
    if len(sys.argv) == 3 and sys.argv[1] == "--export-png":
        from PIL import Image
        out = normalised(read_map())
        im = Image.new("RGB", (W, H))
        for y in range(H):
            for x in range(W):
                im.putpixel((x, y), PNG_COLOURS[out[y][x]])
        im.save(sys.argv[2])
        print("  -> %s" % sys.argv[2])
        return
    if len(sys.argv) == 3 and sys.argv[1] == "--png":
        out = read_png(sys.argv[2])
        px = out
    else:
        px = read_map()
        out = normalised(px)
    keys = patches(px)
    names = [k for row in ROWS for k in row]
    if len(keys) != len(names):
        sys.exit("make_osk_map: %d keys in the picture, %d named" % (len(keys), len(names)))
    with open(OUT, "w", newline="\n") as f:
        f.write("/* The on-screen keyboard's picture and keys: scripts/make_osk_map.py writes this. */\n")
        f.write("enum { kMapW = %d, kMapH = %d, kKeys = %d };\n" % (W, H, len(keys)))
        f.write("/* '1' outline and legend, '2' face, '3' shadow, ' ' nothing */\n")
        f.write("static const char kMap[kMapH][kMapW + 1] = {\n")
        for row in out:
            f.write('    "%s",\n' % "".join(" 123"[v] for v in row))
        f.write("};\n")
        f.write("/* x, y, w, h in the picture; what it types plain and with SHIFT, or what it does */\n")
        f.write("static const OskKey kKey[kKeys] = {\n")
        for (y0, x0, x1, y1, cells), name in zip(keys, names):
            if isinstance(name, tuple):
                esc = lambda c: "'\\%s'" % c if c in "'\\" else "'%s'" % c
                what = "%s, %s, OSK_CHAR" % (esc(name[0]), esc(name[1]))
            else:
                what = "0, 0, OSK_%s" % name
            f.write("    { %3d, %2d, %2d, %2d, %s },\n" % (x0, y0, x1 - x0 + 1, y1 - y0 + 1, what))
        f.write("};\n")
        # ENTER is L-shaped: its box holds part of the key beside it, so its two parts are given.
        y0, x0, x1, y1, cells = keys[names.index("ENTER")]
        top = [y for y in range(y0, y1 + 1) if min(c[0] for c in cells if c[1] == y) > x0 + 1]
        tx = min(c[0] for c in cells if c[1] in top)
        f.write("/* ENTER's two parts (x, y, w, h): its box holds part of the key beside it */\n")
        f.write("static const uint8_t kEnterPart[2][4] = { { %d, %d, %d, %d }, { %d, %d, %d, %d } };\n"
                % (tx, y0, x1 - tx + 1, len(top), x0, y0 + len(top), x1 - x0 + 1, y1 - y0 + 1 - len(top)))
        # The rows a direction moves through: ENTER stands in the second and the third.
        f.write("/* the keys of each row, left to right (ENTER in two) */\n")
        at, rows = 0, []
        for row in ROWS:
            rows.append(list(range(at, at + len(row))))
            at += len(row)
        rows[2].append(rows[1][-1])
        f.write("enum { kRows = %d, kRowMax = %d };\n" % (len(rows), max(len(r) for r in rows)))
        f.write("static const int8_t kRow[kRows][kRowMax + 1] = {\n")
        for r in rows:
            f.write("    { %s, -1 },\n" % ", ".join(str(k) for k in r))
        f.write("};\n")
    print("  -> src/osk_map.inc (%d keys)" % len(keys))


if __name__ == "__main__":
    main()
