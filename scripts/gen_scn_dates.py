#!/usr/bin/env python3
"""src/united_scn_dates.inc: when each shared custom challenge was made, newest first.

The site lists its .SCN files by the files' own dates ("sort_option=date"). Its move to another
server (2026-12-08) gave every file there the copy's time, so that order is now the copy's. The true
date is inside: a .SCN is a 7z, and its members keep the times SWOS 2020 wrote them at. This reads a
folder of downloaded .SCN files and writes the table the CUSTOM list sorts by.

    scripts/gen_scn_dates.py <folder of .SCN files>      (run from anywhere)

Only a file the site's move touched needs a line: one shared since has its true place in the
site's own order (src/united_challenges.c, scn_by_date).
"""
import lzma
import os
import struct
import sys

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "united_scn_dates.inc")
EPOCH = 11644473600     # 1601 to 1970, in seconds


class Reader:
    def __init__(self, data):
        self.d, self.p = data, 0

    def byte(self):
        self.p += 1
        return self.d[self.p - 1]

    def take(self, n):
        self.p += n
        return self.d[self.p - n:self.p]

    def num(self):              # 7z's NUMBER
        first, mask, value = self.byte(), 0x80, 0
        for i in range(8):
            if not first & mask:
                return value | (first & (mask - 1)) << (8 * i)
            value |= self.byte() << (8 * i)
            mask >>= 1
        return value


def unpack_header(data, r):
    """An encoded header's one LZMA folder, unpacked."""
    assert r.byte() == 6                            # PackInfo
    pos = r.num()
    assert r.num() == 1 and r.byte() == 9
    size = r.num()
    assert r.byte() == 0
    assert r.byte() == 7 and r.byte() == 11 and r.num() == 1 and r.byte() == 0 and r.num() == 1
    flags = r.byte()
    assert r.take(flags & 15) == b"\x03\x01\x01" and flags & 0x20      # LZMA
    props = r.take(r.num())
    assert r.byte() == 12
    unpacked = r.num()
    lc = props[0] % 9
    lp, pb = props[0] // 9 % 5, props[0] // 45
    lz = lzma.LZMADecompressor(lzma.FORMAT_RAW, filters=[{
        "id": lzma.FILTER_LZMA1, "lc": lc, "lp": lp, "pb": pb,
        "dict_size": max(4096, struct.unpack("<I", props[1:5])[0])}])
    return lz.decompress(data[32 + pos:32 + pos + size], unpacked)


def made(data):
    """The newest member's time (its challenge.ini, written last), in Unix seconds."""
    assert data[:6] == b"7z\xbc\xaf\x27\x1c"
    off, size = struct.unpack("<QQ", data[12:28])
    head = data[32 + off:32 + off + size]
    while head[0] == 0x17:                          # EncodedHeader
        r = Reader(head)
        r.byte()
        head = unpack_header(data, r)
    # FilesInfo's MTime: id 0x14, size, all defined, not external, then 8 bytes a file
    best = 0
    for i in range(len(head) - 4):
        if head[i] != 0x14:
            continue
        n = head[i + 1] - 2
        if n <= 0 or n % 8 or head[i + 2] != 1 or head[i + 3] != 0 or i + 4 + n > len(head):
            continue
        times = [t // 10**7 - EPOCH for t in struct.unpack("<%dQ" % (n // 8), head[i + 4:i + 4 + n])]
        if all(1.5e9 < t < 2.5e9 for t in times):
            best = max(times)
    assert best, "no file times"
    return best


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    rows = []
    for name in os.listdir(sys.argv[1]):
        if name.endswith(".SCN"):
            with open(os.path.join(sys.argv[1], name), "rb") as f:
                rows.append((made(f.read()), name))
    rows.sort(key=lambda r: (-r[0], r[1]))
    with open(OUT, "w", newline="\n") as f:
        f.write("/* Made by scripts/gen_scn_dates.py: do not edit. The shared custom challenges the site's move\n"
                " * of 2026-12-08 gave new file dates, newest first by the date inside each (Unix seconds). */\n")
        for when, name in rows:
            f.write('{ %d, "%s" },\n' % (when, name.replace("\\", "\\\\").replace('"', '\\"')))
    print("%s: %d challenges" % (os.path.relpath(OUT), len(rows)))


if __name__ == "__main__":
    main()
