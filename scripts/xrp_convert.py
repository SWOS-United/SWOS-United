#!/usr/bin/env python3
"""Turn an `.XRP` of the Xbox 360 game's PC port into the `.swr` the replay rig reads.

The port (the native recompilation xgd_convert.py speaks of) records every match as an
`.XRP`: the drawn part as a `.SRP` has it (META, FRMS, SEEK, CHAP) and, in chunks of its
own, what the match was played from:

    XPAD  per iteration of the match loop, 12 + 12 bytes: the pads of users 0 and 1 at
          its top (XINPUT_GAMEPAD, big-endian)
    XSET  pieces of the game's memory as the first iteration starts: the setup
    XSIM  pieces of the game's memory at the top of every iteration: Rand, the clock,
          the camera, both TeamGeneralInfo, the goals, each sprite's onScreen

XSET and XSIM begin with their piece list (u16 version 1, u16 count, then u32 address and
u32 length each); XSIM's pieces then repeat once per iteration. Record j of XSIM / XPAD is
what record j of a first.bin / frames.bin recording would hold, so the conversion is
xgd_convert.py's, at a level that needs nothing more than these pieces ("scalars": the
camera, the clock, the goals, the game state, Rand and the timers, compared every frame).
The sprites themselves are compared afterwards, against FRMS: xrp_verify.py.

    xrp_convert.py IN.XRP OUT.swr
"""

import argparse
import struct
import sys
import zlib

import xgd_convert as X

HEADER, DIR = 32, 16
DATA_HI = 0x826E4B4C


def load_xrp(path):
    data = open(path, "rb").read()
    if data[:4] != b"SWXR":
        raise SystemExit("%s: not an .XRP" % path)
    count = struct.unpack_from(">H", data, 20)[0]
    if zlib.crc32(data[HEADER:]) & 0xFFFFFFFF != struct.unpack_from(">I", data, 24)[0]:
        raise SystemExit("%s: CRC mismatch" % path)
    chunks = {}
    for i in range(count):
        fourcc, off, stored, raw = struct.unpack_from(">4sIII", data, HEADER + i * DIR)
        body = data[off:off + stored]
        if stored != raw:
            body = zlib.decompress(body, -15)
        chunks[fourcc.decode("latin-1")] = body
    return chunks


def pieces(body):
    version, n = struct.unpack_from(">HH", body, 0)
    if version != 1:
        raise SystemExit("piece list version %d" % version)
    return [struct.unpack_from(">II", body, 4 + 8 * i) for i in range(n)], 4 + 8 * n


class XrpRecording(X.Recording):
    """xgd_convert's Recording, read from an .XRP's XSET, XSIM and XPAD."""

    def __init__(self, path):
        c = load_xrp(path)
        for need in ("XSET", "XSIM", "XPAD"):
            if need not in c:
                raise SystemExit("%s: no %s chunk (recorded before the port wrote it)" % (path, need))
        # first.bin as far as XSET holds it (zeros elsewhere)
        first = bytearray(DATA_HI - X.DATA_LO)
        plist, o = pieces(c["XSET"])
        for addr, n in plist:
            first[addr - X.DATA_LO:addr - X.DATA_LO + n] = c["XSET"][o:o + n]
            o += n
        self.first = bytes(first)
        plist, o = pieces(c["XSIM"])
        self.f = c["XSIM"]
        self.head = o
        self.ranges = [(a, a + n) for a, n in plist]
        self.size = sum(n for _, n in plist)
        self.count = (len(self.f) - o) // self.size
        self.pads = c["XPAD"]
        if len(self.pads) // 24 != self.count:
            raise SystemExit("XPAD has %d records, XSIM %d" % (len(self.pads) // 24, self.count))

    def off(self, addr):
        o = 0
        for lo, hi in self.ranges:
            if lo <= addr < hi:
                return o + addr - lo
            o += hi - lo
        raise KeyError("0x%08X is not in XSIM" % addr)

    def pad(self, rec, user):
        return struct.unpack_from(">H", self.pads, 24 * rec + 12 * user)[0]

    def stick(self, rec, user):
        return struct.unpack_from(">hh", self.pads, 24 * rec + 12 * user + 4)


def main():
    ap = argparse.ArgumentParser(description=".XRP of the Xbox 360 game's port -> .swr")
    ap.add_argument("xrp", help="IN.XRP")
    ap.add_argument("out", help="OUT.swr")
    ap.add_argument("--frames", type=int, default=0, help="only the first N frames")
    a = ap.parse_args()
    # xgd_convert's options, at their defaults
    args = argparse.Namespace(shift=1, tick=None, pitch_type=None, price_rank_offset=0,
                              pitch_type_or_season=1, game_length=0, season=-1, min_substitutes=-1,
                              view_width=320, view_height=256)
    return X.emit(a.xrp, a.out, "scalars", a.frames, args, rec=XrpRecording(a.xrp))


if __name__ == "__main__":
    sys.exit(main())
