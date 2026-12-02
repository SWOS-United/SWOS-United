#!/usr/bin/env python3
"""Compare the picture of an `.XRP` (the Xbox 360 game's port) with ours replaying it.

    xrp_convert.py IN.XRP m.swr
    bin/SWOS --replay-test=m.swr --replay-level=scalars --record-replay=ours.SRP
    xrp_verify.py IN.XRP ours.SRP

Frame k of both is the picture after k + 1 iterations of the match loop. A frame
agrees when the camera, the clock, the score and every sprite (image, position) are
the same -- as a set: sprites at the same depth may come in either order. Not
compared, because they are the picture's and not the match's:

  - the corner flag (images 1070..1073): the game draws it at the corner nearest to
    its own HD camera, we at the one nearest to ours;
  - the crowd's pattern;
  - frame 0: the game's first iteration draws before the players are on its list of
    sprites (only the boards and the pitch's own sprites), ours draws them;
  - a frame on which the port shows its previous picture again (the frame after a
    goal's replay, the camera parking at the final whistle) where we already show the
    next one: counted as "held".

Exit status 0 when every frame agrees (held ones aside).
"""

import collections
import struct
import sys
import zlib

CORNER_FLAG = range(1070, 1074)


def load(path):
    data = open(path, "rb").read()
    if data[:4] not in (b"SWXR", b"SWRP"):
        raise SystemExit("%s: neither .XRP nor .SRP" % path)
    count = struct.unpack_from(">H", data, 20)[0]
    chunks = {}
    for i in range(count):
        fourcc, off, stored, raw = struct.unpack_from(">4sIII", data, 32 + 16 * i)
        body = data[off:off + stored]
        chunks[fourcc.decode("latin-1")] = zlib.decompress(body, -15) if stored != raw else body
    return chunks


def frames(frms):
    o = 0
    while o < len(frms):
        n, cx, cy, g1, g2, _crowd, minute, _ad = struct.unpack_from(">HiiHHHHH", frms, o)
        spr = collections.Counter(struct.unpack_from(">Hhh", frms, o + 20 + 6 * i) for i in range(n))
        for s in list(spr):
            if s[0] in CORNER_FLAG:
                del spr[s]
        yield (cx >> 16, cy >> 16, g1, g2, minute), spr
        o += 20 + 6 * n


def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    theirs = list(frames(load(sys.argv[1])["FRMS"]))
    ours = list(frames(load(sys.argv[2])["FRMS"]))
    n = min(len(theirs), len(ours))
    held, bad = [], []
    for k in range(1, n):
        if theirs[k] == ours[k]:
            continue
        if k and theirs[k] == theirs[k - 1] and (k + 1 >= n or theirs[k + 1] == ours[k + 1]):
            held.append(k)
            continue
        bad.append(k)
    print("%s: %d frames, ours %d; compared %d (from frame 1): %d agree, %d held, %d differ"
          % (sys.argv[1], len(theirs), len(ours), n - 1, n - 1 - len(held) - len(bad), len(held), len(bad)))
    if held:
        print("  held:", held[:20])
    for k in bad[:5]:
        (h1, s1), (h2, s2) = theirs[k], ours[k]
        print("  frame %d: camera/score/minute %s vs ours %s" % (k, h1, h2))
        print("    only theirs:", sorted((s1 - s2).elements()))
        print("    only ours:  ", sorted((s2 - s1).elements()))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
