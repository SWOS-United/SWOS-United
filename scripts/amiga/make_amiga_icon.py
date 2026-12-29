#!/usr/bin/env python3
"""
make_amiga_icon.py -- the SWOS drawer's program icon (packaging/amiga/SWOS/SWOS.info) from
the SWOS United logo, as a classic (planar) Workbench icon.

    scripts/amiga/make_amiga_icon.py [--preview OUT.ppm]

A classic icon holds pen numbers, not colours: Workbench draws pen N in the screen's colour N.
So the picture is made for one Workbench palette, PALETTE below (pen: r, g, b); pens it does
not list are never used. Pen 0 is the window's background: the logo's transparent pixels.

Reads docs/images/swosunited-logo.png (8-bit RGBA, no interlace: read here with zlib, so no
image library is needed), scales it down by area, takes each pixel's nearest pen, and writes
the two images (the second, shown while the icon is selected, a shade darker) into the old
icon's DiskObject, whose default tool and tooltypes stay as they are. Pure Python 3.
"""
import os
import struct
import sys
import zlib

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
LOGO = os.path.join(ROOT, "docs", "images", "swosunited-logo.png")
ICON = os.path.join(ROOT, "packaging", "amiga", "SWOS", "SWOS.info")

WIDTH = 112             # the logo's width on the icon; its height follows the logo's shape
DEPTH = 3               # 8 pens: Palette prefs' own, the same on every Workbench screen

# OS 3.2's Palette prefs, the 8 pens as Playa's Workbench has them (pen: colour).
PALETTE = {
    0: (169, 169, 169),     # background (the logo's transparent pixels too)
    1: (5, 5, 5),
    2: (249, 249, 249),
    3: (92, 129, 189),
    4: (211, 47, 48),
    5: (73, 233, 75),
    6: (3, 56, 230),
    7: (249, 150, 6),
}


def read_png(path):
    d = open(path, "rb").read()
    if d[:8] != b"\x89PNG\r\n\x1a\n":
        sys.exit(f"{path}: not a PNG")
    pos, idat, w = 8, b"", 0
    while pos < len(d):
        n, kind = struct.unpack(">I4s", d[pos:pos + 8])
        body = d[pos + 8:pos + 8 + n]
        if kind == b"IHDR":
            w, h, bd, ct, _, _, il = struct.unpack(">IIBBBBB", body)
            if bd != 8 or ct != 6 or il:
                sys.exit(f"{path}: only 8-bit RGBA without interlace is read here")
        elif kind == b"IDAT":
            idat += body
        pos += 12 + n
    raw = zlib.decompress(idat)
    stride = w * 4
    rows, prev, p = [], bytearray(stride), 0
    for _ in range(h):
        f = raw[p]
        line = bytearray(raw[p + 1:p + 1 + stride])
        p += 1 + stride
        for i in range(stride):
            a = line[i - 4] if i >= 4 else 0
            b = prev[i]
            c = prev[i - 4] if i >= 4 else 0
            if f == 1:
                line[i] = (line[i] + a) & 255
            elif f == 2:
                line[i] = (line[i] + b) & 255
            elif f == 3:
                line[i] = (line[i] + ((a + b) >> 1)) & 255
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 255
        rows.append(line)
        prev = line
    return w, h, rows


def scale(w, h, rows, ow, oh):
    """Area average, alpha-weighted colour; returns rows of (r, g, b, a)."""
    out = []
    for y in range(oh):
        y0, y1 = y * h // oh, max(y * h // oh + 1, (y + 1) * h // oh)
        line = []
        for x in range(ow):
            x0, x1 = x * w // ow, max(x * w // ow + 1, (x + 1) * w // ow)
            r = g = b = a = n = 0
            for yy in range(y0, y1):
                row = rows[yy]
                for xx in range(x0, x1):
                    q = row[xx * 4:xx * 4 + 4]
                    r += q[0] * q[3]; g += q[1] * q[3]; b += q[2] * q[3]; a += q[3]; n += 1
            line.append((r // a, g // a, b // a, a // n) if a else (0, 0, 0, 0))
        out.append(line)
    return out


def nearest(rgb, pens):
    r, g, b = rgb
    best, bd = 0, None
    for pen, (pr, pg, pb) in pens:
        # weighted RGB distance (green counts most, as the eye sees it)
        dist = 2 * (r - pr) ** 2 + 4 * (g - pg) ** 2 + 3 * (b - pb) ** 2
        if bd is None or dist < bd:
            best, bd = pen, dist
    return best


GREYS = (0, 1, 2)           # the pens a greyish pixel may take: its edges' smoothing is no colour


def to_pens(img, pens):
    grey_pens = [(p, c) for p, c in pens if p in GREYS]
    out = []
    for line in img:
        row = []
        for r, g, b, a in line:
            if a < 128:
                row.append(0)
            else:
                grey = max(r, g, b) - min(r, g, b) < 48
                row.append(nearest((r, g, b), grey_pens if grey else pens))
        out.append(row)
    return out


def selected(img, pix):
    """The picture while the icon is selected: the logo a step darker -- white grey, grey black."""
    out = []
    for line, prow in zip(img, pix):
        row = []
        for (r, g, b, a), p in zip(line, prow):
            if a < 128:
                row.append(0)
            else:
                row.append({2: 0, 0: 1}.get(p, p))
        out.append(row)
    return out


def planes(pix, w, h, depth):
    words = (w + 15) // 16
    data = bytearray()
    for plane in range(depth):
        for y in range(h):
            for wd in range(words):
                v = 0
                for bit in range(16):
                    x = wd * 16 + bit
                    if x < w and (pix[y][x] >> plane) & 1:
                        v |= 0x8000 >> bit
                data += struct.pack(">H", v)
    return bytes(data)


def image_struct(pix, w, h, depth):
    head = struct.pack(">hhhhhIBBI", 0, 0, w, h, depth, 1, (1 << depth) - 1, 0, 0)
    return head + planes(pix, w, h, depth)


def old_image_size(data, pos):
    _, _, w, h, depth, ptr = struct.unpack(">hhhhhI", data[pos:pos + 14])
    return 20 + (((w + 15) // 16) * 2 * h * depth if ptr else 0)


def main():
    preview = None
    if "--preview" in sys.argv:
        preview = sys.argv[sys.argv.index("--preview") + 1]
    pens = [(p, c) for p, c in PALETTE.items() if c is not None]
    w, h, rows = read_png(LOGO)
    ow, oh = WIDTH, round(WIDTH * h / w)
    small = scale(w, h, rows, ow, oh)
    norm = to_pens(small, pens)
    sel = selected(small, norm)

    data = bytearray(open(ICON, "rb").read())
    if struct.unpack(">H", data[0:2])[0] != 0xE310 or data[48] != 4:
        sys.exit(f"{ICON}: not a project icon")
    if bytes(data[78:]).find(b"FORM") >= 0:
        sys.exit(f"{ICON}: has a colour icon, which this does not rewrite")
    pos = 78
    end = pos + old_image_size(data, pos)
    if struct.unpack(">I", data[26:30])[0]:
        end += old_image_size(data, end)
    struct.pack_into(">hh", data, 12, ow, oh)                 # the Gadget's width and height
    struct.pack_into(">H", data, 16, 0x0006)                  # GADGIMAGE | GADGHIMAGE: two images
    struct.pack_into(">II", data, 22, 1, 1)                   # GadgetRender, SelectRender: present
    new = data[:78] + image_struct(norm, ow, oh, DEPTH) + image_struct(sel, ow, oh, DEPTH) + data[end:]
    open(ICON, "wb").write(new)
    print(f"{ICON}: {ow}x{oh}, {DEPTH} planes, {len(new)} bytes")

    if preview:
        bg = (170, 170, 170)
        with open(preview, "wb") as f:
            f.write(b"P6 %d %d 255\n" % (ow, oh * 2 + 4))
            for img in (norm, [[0] * ow] * 4, sel):
                for row in img:
                    for p in row:
                        f.write(bytes(PALETTE[p]))


if __name__ == "__main__":
    main()
