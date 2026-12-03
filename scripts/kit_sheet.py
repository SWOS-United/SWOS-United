#!/usr/bin/env python3
"""kit_sheet.py -- sheets of teams' kits (shirt, shorts, socks: home and away), drawn with the game's
own menu kit art and its kit colours (the 10 base colours and their variants).

    SWOS_DUMP_KITS=kitart.json bin/SWOS.x86_64 --world=2627     # the art, once (src/kit_art.c)
    python3 -I scripts/kit_sheet.py kitart.json TEAMS.json OUTDIR [--scale N] [--pages SPEC]

TEAMS.json is a team file of data_json (a world's teams/ITALY.json, ...). --pages groups its divisions
into pages: "0,1|2-4|5-9|10-13" (the default: every division on one page). A page is a PNG,
OUTDIR/<country>_<n>.png: each division a heading, then its clubs in its file order, 8 a row.
No libraries: the PNG is written by hand, the names in a small built-in font.
"""
import json
import os
import struct
import sys
import zlib

FONT = {  # 5x7, rows top to bottom, 5 bits each (MSB left)
    'A': [14, 17, 17, 31, 17, 17, 17], 'B': [30, 17, 17, 30, 17, 17, 30], 'C': [14, 17, 16, 16, 16, 17, 14],
    'D': [30, 17, 17, 17, 17, 17, 30], 'E': [31, 16, 16, 30, 16, 16, 31], 'F': [31, 16, 16, 30, 16, 16, 16],
    'G': [14, 17, 16, 23, 17, 17, 15], 'H': [17, 17, 17, 31, 17, 17, 17], 'I': [14, 4, 4, 4, 4, 4, 14],
    'J': [7, 2, 2, 2, 2, 18, 12], 'K': [17, 18, 20, 24, 20, 18, 17], 'L': [16, 16, 16, 16, 16, 16, 31],
    'M': [17, 27, 21, 21, 17, 17, 17], 'N': [17, 17, 25, 21, 19, 17, 17], 'O': [14, 17, 17, 17, 17, 17, 14],
    'P': [30, 17, 17, 30, 16, 16, 16], 'Q': [14, 17, 17, 17, 21, 18, 13], 'R': [30, 17, 17, 30, 20, 18, 17],
    'S': [15, 16, 16, 14, 1, 1, 30], 'T': [31, 4, 4, 4, 4, 4, 4], 'U': [17, 17, 17, 17, 17, 17, 14],
    'V': [17, 17, 17, 17, 17, 10, 4], 'W': [17, 17, 17, 21, 21, 21, 10], 'X': [17, 17, 10, 4, 10, 17, 17],
    'Y': [17, 17, 10, 4, 4, 4, 4], 'Z': [31, 1, 2, 4, 8, 16, 31],
    '0': [14, 17, 19, 21, 25, 17, 14], '1': [4, 12, 4, 4, 4, 4, 14], '2': [14, 17, 1, 2, 4, 8, 31],
    '3': [31, 2, 4, 2, 1, 17, 14], '4': [2, 6, 10, 18, 31, 2, 2], '5': [31, 16, 30, 1, 1, 17, 14],
    '6': [6, 8, 16, 30, 17, 17, 14], '7': [31, 1, 2, 4, 8, 8, 8], '8': [14, 17, 17, 14, 17, 17, 14],
    '9': [14, 17, 17, 15, 1, 2, 12], ' ': [0] * 7, '.': [0, 0, 0, 0, 0, 12, 12], "'": [4, 4, 8, 0, 0, 0, 0],
    '-': [0, 0, 0, 31, 0, 0, 0], '/': [1, 1, 2, 4, 8, 16, 16], '&': [12, 18, 20, 8, 21, 18, 13],
    '(': [2, 4, 8, 8, 8, 4, 2], ')': [8, 4, 2, 2, 2, 4, 8], ':': [0, 12, 12, 0, 12, 12, 0],
}

BG = (40, 44, 64)
HEAD = (255, 220, 60)
TEXT = (235, 235, 235)


def rgb12(v):
    r, g, b = (v >> 8) & 15, (v >> 4) & 15, v & 15
    return (r * 17, g * 17, b * 17)


class Canvas:
    def __init__(self, w, h):
        self.w, self.h = w, h
        self.px = bytearray(bytes(BG) * (w * h))

    def put(self, x, y, c):
        if 0 <= x < self.w and 0 <= y < self.h:
            i = 3 * (y * self.w + x)
            self.px[i:i + 3] = bytes(c)

    def block(self, x, y, s, c):
        for dy in range(s):
            for dx in range(s):
                self.put(x + dx, y + dy, c)

    def text(self, x, y, s, c, t):
        for ch in t.upper():
            g = FONT.get(ch, FONT[' '])
            for r, bits in enumerate(g):
                for k in range(5):
                    if bits & (16 >> k):
                        self.block(x + k * s, y + r * s, s, c)
            x += 6 * s

    def png(self, path):
        raw = b''.join(b'\0' + bytes(self.px[3 * y * self.w:3 * (y + 1) * self.w]) for y in range(self.h))

        def chunk(t, d):
            return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
        with open(path, 'wb') as f:
            f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', self.w, self.h, 8, 2, 0, 0, 0)) +
                    chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))


class Art:
    def __init__(self, d):
        self.spr = d['sprites']
        self.pal = [rgb12(v) for v in d['palette']]
        self.col = {int(b): rgb12(v[1]) for b, v in d['kit_colours'].items()}
        self.index = d['shirts_index']
        self.types = d['shirt_types']

    def colour(self, byte):
        """A kit colour byte as the game draws it (an unknown variant: its base colour)."""
        if byte in self.col:
            return self.col[byte]
        base = byte & 0x0F
        return self.col.get(base if base < 10 else 0, (255, 0, 255))

    def draw(self, cv, part, table, x, y, s):
        sp = self.spr[part]
        for r in range(sp['h']):
            for c in range(sp['w']):
                v = sp['px'][r * sp['w'] + c]
                if v:
                    cv.block(x + c * s, y + r * s, s, table.get(v, self.pal[v]))

    def kit(self, cv, k, x, y, s):
        """k = (type, stripes, basic, shorts, socks): shirt, then shorts, then socks, centred."""
        typ, stripes, basic, shorts, socks = k
        base = typ & 0x0F if (typ & 0x0F) <= 3 else 0
        shirt = {}
        for i in range(8):
            shirt[self.index[i] // 2] = self.colour(basic) if self.types[base * 8 + i] == 2 else self.colour(stripes)
        w = self.spr['shirt']['w']
        self.draw(cv, 'shirt', shirt, x, y, s)
        y += (self.spr['shirt']['h'] + 1) * s
        self.draw(cv, 'shorts', {11: self.colour(shorts)}, x + (w - self.spr['shorts']['w']) * s // 2, y, s)
        y += (self.spr['shorts']['h'] + 1) * s
        self.draw(cv, 'socks', {11: self.colour(socks)}, x + (w - self.spr['socks']['w']) * s // 2, y, s)


def kits_of(t):
    """The two kits as colour bytes: a part's base colour (<part>_color) and its variant
    (<part>_variant, written only when not 0) in one byte, base low, variant high -- the game's."""
    def kit(side):
        def c(part):
            return (t['%s_%s_color' % (side, part)] & 0x0F) | (t.get('%s_%s_variant' % (side, part), 0) << 4)
        return (t['%s_shirt_type' % side], c('stripes'), c('basic'), c('shorts'), c('socks'))
    return kit('primary'), kit('secondary')


def parse_pages(spec, divisions):
    if not spec:
        return [sorted(divisions)]
    pages = []
    for part in spec.split('|'):
        page = []
        for item in part.split(','):
            if '-' in item:
                a, b = item.split('-')
                page += list(range(int(a), int(b) + 1))
            else:
                page.append(int(item))
        pages.append([d for d in page if d in divisions])
    return pages


def main():
    args = sys.argv[1:]
    scale, spec, names = 2, '', {}
    if '--scale' in args:
        i = args.index('--scale')
        scale = int(args[i + 1])
        del args[i:i + 2]
    if '--pages' in args:
        i = args.index('--pages')
        spec = args[i + 1]
        del args[i:i + 2]
    if '--names' in args:                   # "0=SERIE A;1=SERIE B;..."
        i = args.index('--names')
        for kv in args[i + 1].split(';'):
            k, v = kv.split('=', 1)
            names[int(k)] = v
        del args[i:i + 2]
    art = Art(json.load(open(args[0])))
    teams = json.loads(open(args[1], 'rb').read().decode('latin-1'))['teams']
    out = args[2]
    os.makedirs(out, exist_ok=True)
    country = os.path.basename(args[1])[:-5]
    by_div = {}
    for e in teams:
        t = e['team']
        by_div.setdefault(t.get('league', 0), []).append(t)
    s = scale
    kw = art.spr['shirt']['w']
    kh = art.spr['shirt']['h'] + art.spr['shorts']['h'] + art.spr['socks']['h'] + 2
    cell_w = (2 * kw + 6) * s + 8 * s
    cell_h = kh * s + 14 * s
    per_row = 8
    head_h = 14 * s
    for n, page in enumerate(parse_pages(spec, by_div), 1):
        rows = sum((len(by_div[d]) + per_row - 1) // per_row for d in page)
        h = 10 * s + len(page) * head_h + rows * cell_h + 4 * s
        cv = Canvas(per_row * cell_w + 8 * s, h)
        y = 4 * s
        for d in page:
            cv.text(4 * s, y + 3 * s, s, HEAD, names.get(d, 'DIVISION %d' % (d + 1)))
            y += head_h
            for i, t in enumerate(by_div[d]):
                x = 4 * s + (i % per_row) * cell_w
                yy = y + (i // per_row) * cell_h
                home, away = kits_of(t)
                art.kit(cv, home, x + 2 * s, yy, s)
                art.kit(cv, away, x + 2 * s + (kw + 6) * s, yy, s)
                name = t['team_name'][:16]
                ts = max(1, s - 1)          # (the names one step smaller than the kits)
                cv.text(x + (cell_w - 8 * s - len(name) * 6 * ts) // 2, yy + kh * s + 3 * s, ts, TEXT, name)
            y += (len(by_div[d]) + per_row - 1) // per_row * cell_h
        path = os.path.join(out, '%s_%d.png' % (country, n))
        cv.png(path)
        print('kit_sheet: %s (%d divisions, %dx%d)' % (path, len(page), cv.w, cv.h))


if __name__ == '__main__':
    main()
