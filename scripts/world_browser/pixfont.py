"""A TrueType font made from the game's own menu glyphs (the sprites DrawMenuText draws), so the
world browser's text is the game's pixel for pixel. No font library: the tables are written here.

A glyph sprite has two kinds of pixel: the body (bit 1, drawn in the text's colour) and the shadow
(bit 3, the menu palette's colour 8). The shadow is not always the body moved one pixel, so a CSS
text-shadow cannot draw it: each glyph is a COLR v0 colour glyph of two layers, the shadow in its
fixed colour (CPAL) and the body in the foreground colour -- CSS `color` still colours the text.

One game pixel is 128 units of a 1024 em, so `font-size: 8px` draws the font 1:1 and any multiple
of 8 stays on whole pixels. The em is 8 game pixels: 7 above the baseline, 1 below, each glyph's top
rows centred in it (the small font's 6 rows a pixel below the line's top, the big font's 8 fill it).
"""
import struct

PX = 128
UPEM = 8 * PX
ASCENT = 7 * PX
DESCENT = PX


def _rects(w, h, px, want):
    """The pixels equal to `want`, as rectangles (row runs, merged down while they line up)."""
    out, open_ = [], {}
    for r in range(h):
        row = px[r * w:(r + 1) * w]
        runs, c = [], 0
        while c < w:
            if row[c] == want:
                c0 = c
                while c < w and row[c] == want:
                    c += 1
                runs.append((c0, c))
            else:
                c += 1
        nxt = {}
        for run in runs:
            if run in open_:
                nxt[run] = open_.pop(run)
            else:
                nxt[run] = r
        for (c0, c1), r0 in open_.items():
            out.append((c0, r0, c1, r))
        open_ = nxt
    for (c0, c1), r0 in open_.items():
        out.append((c0, r0, c1, h))
    return out


def _glyf(rects, top):
    """A simple glyph of rectangles (game pixels, rows from the top), as glyf bytes + its bbox."""
    if not rects:
        return b'', (0, 0, 0, 0), 0, 0
    pts, ends = [], []
    for c0, r0, c1, r1 in rects:
        x0, x1 = c0 * PX, c1 * PX
        y1, y0 = top - r0 * PX, top - r1 * PX
        pts += [(x0, y0), (x0, y1), (x1, y1), (x1, y0)]         # clockwise: filled
        ends.append(len(pts) - 1)
    xs, ys = [p[0] for p in pts], [p[1] for p in pts]
    bbox = (min(xs), min(ys), max(xs), max(ys))
    b = struct.pack('>hhhhh', len(ends), *bbox)
    b += struct.pack('>%dH' % len(ends), *ends) + struct.pack('>H', 0)
    b += bytes([1]) * len(pts)                                    # on curve, 16-bit deltas
    px_, py_ = 0, 0
    xb, yb = b'', b''
    for x, y in pts:
        xb += struct.pack('>h', x - px_)
        yb += struct.pack('>h', y - py_)
        px_, py_ = x, y
    return b + xb + yb, bbox, len(pts), len(ends)


def _checksum(data):
    data += b'\0' * (-len(data) % 4)
    return sum(struct.unpack('>%dI' % (len(data) // 4), data)) & 0xFFFFFFFF


def _name_table(family):
    recs = [(1, family), (2, 'Regular'), (3, family + ' Regular'), (4, family), (6, family.replace(' ', ''))]
    strings, rows, off = b'', [], 0
    for nid, s in recs:
        e = s.encode('utf-16-be')
        rows.append(struct.pack('>HHHHHH', 3, 1, 0x409, nid, len(e), off))
        strings += e
        off += len(e)
    return struct.pack('>HHH', 0, len(recs), 6 + 12 * len(recs)) + b''.join(rows) + strings


def build(font, family, shadow_rgb):
    """font: {'spacing', 'space', 'glyphs': {code: {'w','h','px'}}} from the kit dump; -> TTF bytes."""
    spacing, space = font['spacing'], font['space']
    glyphs = [(b'', (0, 0, 0, 0), 0, 0, 4 * PX), (b'', (0, 0, 0, 0), 0, 0, space * PX)]   # .notdef, space
    cmap = {32: 1}
    layers = []                                               # (base gid, shadow gid)
    for code in sorted(font['glyphs'], key=int):
        g = font['glyphs'][code]
        adv = (g['w'] + spacing) * PX
        top = ASCENT - (8 - g['h']) // 2 * PX            # (centred in the 8-pixel line)
        body = _glyf(_rects(g['w'], g['h'], g['px'], 2), top)
        shadow = _glyf(_rects(g['w'], g['h'], g['px'], 8), top)
        base = len(glyphs)
        glyphs.append(body + (adv,))
        cmap[int(code)] = base
        if shadow[0]:
            glyphs.append(shadow + (adv,))
            layers.append((base, base + 1))
    n = len(glyphs)

    glyf, loca = b'', []
    for g in glyphs:
        loca.append(len(glyf))
        glyf += g[0] + b'\0' * (-len(g[0]) % 4)
    loca.append(len(glyf))
    xmin = min(g[1][0] for g in glyphs if g[0])
    ymin = min(g[1][1] for g in glyphs if g[0])
    xmax = max(g[1][2] for g in glyphs if g[0])
    ymax = max(g[1][3] for g in glyphs if g[0])
    maxadv = max(g[4] for g in glyphs)

    t = {}
    t[b'head'] = struct.pack('>IIIIHHqqhhhhHHhhh', 0x00010000, 0x00010000, 0, 0x5F0F3CF5, 0x000B, UPEM,
                             0, 0, xmin, ymin, xmax, ymax, 0, 8, 2, 1, 0)
    t[b'hhea'] = struct.pack('>IhhhHhhhhhhhhhhhH', 0x00010000, ASCENT, -DESCENT, 0, maxadv, 0, 0, xmax,
                             1, 0, 0, 0, 0, 0, 0, 0, n)
    t[b'maxp'] = struct.pack('>IHHHHHHHHHHHHHH', 0x00010000, n, max(g[2] for g in glyphs),
                             max(g[3] for g in glyphs), 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0)
    t[b'OS/2'] = struct.pack('>HhHHHhhhhhhhhhhh10sIIII4sHHHhhhHHIIhhHHH', 4, maxadv // 2, 400, 5, 0,
                             PX * 4, PX * 4, 0, 0, PX * 4, PX * 4, 0, PX * 4, PX, PX * 2, 0, b'\0' * 10,
                             1, 0, 0, 0, b'SWOS', 0x40 | 0x80, 32, max(cmap), ASCENT, -DESCENT, 0,
                             ASCENT, DESCENT, 1, 0, 5 * PX, 6 * PX, 0, 32, 0)
    t[b'hmtx'] = b''.join(struct.pack('>Hh', g[4], g[1][0]) for g in glyphs)
    t[b'loca'] = struct.pack('>%dI' % len(loca), *loca)
    t[b'glyf'] = glyf
    # cmap: format 4, one segment per character, then the 0xFFFF end
    codes = sorted(cmap) + [0xFFFF]
    seg = len(codes)
    ends = struct.pack('>%dH' % seg, *codes)
    starts = struct.pack('>%dH' % seg, *codes)
    deltas = struct.pack('>%dh' % seg, *[((cmap[c] - c + 0x8000) % 0x10000) - 0x8000 if c != 0xFFFF else 1
                                       for c in codes])
    ranges = struct.pack('>%dH' % seg, *([0] * seg))
    sr = 2 ** (seg.bit_length() - 1) * 2
    sub = struct.pack('>HHHHHHH', 4, 0, 0, seg * 2, sr, sr.bit_length() - 2, seg * 2 - sr)
    sub += ends + b'\0\0' + starts + deltas + ranges
    sub = sub[:2] + struct.pack('>H', len(sub)) + sub[4:]
    t[b'cmap'] = struct.pack('>HHHHI', 0, 1, 3, 1, 12) + sub
    t[b'name'] = _name_table(family)
    t[b'post'] = struct.pack('>IihhIIIII', 0x00030000, 0, -PX, PX, 1, 0, 0, 0, 0)
    # COLR v0: shadow layer (palette 0), then the body in the foreground colour
    base = b''.join(struct.pack('>HHH', b, i * 2, 2) for i, (b, s) in enumerate(layers))
    lay = b''.join(struct.pack('>HH', s, 0) + struct.pack('>HH', b, 0xFFFF) for b, s in layers)
    t[b'COLR'] = struct.pack('>HHIIH', 0, len(layers), 14, 14 + len(base), len(layers) * 2) + base + lay
    r, g, b = shadow_rgb
    t[b'CPAL'] = struct.pack('>HHHHIH', 0, 1, 1, 1, 14, 0) + bytes([b, g, r, 255])

    tags = sorted(t)
    nt = len(tags)
    es = 2 ** (nt.bit_length() - 1)
    head = struct.pack('>IHHHH', 0x00010000, nt, es * 16, es.bit_length() - 1, nt * 16 - es * 16)
    off = 12 + 16 * nt
    dirs, body = b'', b''
    for tag in tags:
        data = t[tag]
        dirs += struct.pack('>4sIII', tag, _checksum(data), off + len(body), len(data))
        body += data + b'\0' * (-len(data) % 4)
    out = bytearray(head + dirs + body)
    adj = (0xB1B0AFBA - _checksum(bytes(out))) & 0xFFFFFFFF
    hoff = None                          # head's offset, from the directory: checksumAdjustment at +8
    for i in range(nt):
        tag, _, o, _ = struct.unpack('>4sIII', out[12 + 16 * i:28 + 16 * i])
        if tag == b'head':
            hoff = o
    struct.pack_into('>I', out, hoff + 8, adj)
    return bytes(out)
