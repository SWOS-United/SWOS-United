#!/usr/bin/env python3
"""The kit overlay of a mod (<mod>/kit_overlay/, "sprites": "kit_overlay") from the hand-drawn masks.

    scripts/kit_shading/make_kit_overlay.py BENCH_SHEET.png [-o bin/mods/component-system/kit_overlay]

An overlay holds no pixel of the game's art: three 320x256 pictures that say, for the pixels they
change, what becomes of the player's own sprite sheet there (src/jag_graphics.c,
JagGfx_OverlayBank). A pixel of them is

    clear             nothing said
    a LEVEL colour    00FFFF 00BBBB 007777 003333, lightest first: the kit pixel there takes that
                      shade of its role (stripes, shirt, shorts, socks -- the game knows which)
    any other colour  the pixel is drawn in it; the game fits it to its palette, so use colours
                      the palette holds (the masks here do)

The masks beside this script are drawn the same way, with magenta (FF00FF) for "nothing":

    mask_players.png -> CJCTEAMF.png, for the three outfield sheets CJCTEAM1-3: as drawn
    mask_keeper.png  -> CJCTEAMG.png: as drawn
    mask_bench.png   -> CJCBENCH.png: the referee, the bench and the coaches, where a level means
                        more than one thing, so that picture is worked out here --
        the referee's shirt        the level (the game colours it black or his clash colour);
                                   which pixels are shirt is src/clash_kit_masks.inc
        the rest of the referee    black in four tones, as colours: 333333 222222 111111 000000
        a bench player's kit       the level (sheet colours 15 and 11)
        the bench keeper           green in four tones, as colours (sheet colours 14 and 8)
        a colour in the mask       that colour (the coaches are drawn so throughout)

BENCH_SHEET is the 16-colour CJCBENCH sheet of an installed game as a 320x256 picture (SwosGfx
writes one). It is read to tell those cases apart and is not part of the output.
"""
import argparse, os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
LEVELS = ((0, 255, 255), (0, 187, 187), (0, 119, 119), (0, 51, 51))
NONE = (255, 0, 255)
# The sheet's 16 colours, as SwosGfx writes them.
SHEET = [(112, 80, 0), (152, 152, 152), (252, 252, 252), (0, 0, 0), (100, 32, 0), (184, 68, 0),
         (252, 100, 0), (96, 80, 0), (0, 32, 0), (80, 80, 0), (252, 0, 0), (0, 0, 252),
         (100, 0, 32), (152, 152, 252), (0, 220, 0), (252, 252, 0)]
REFEREE_TONES = ((0x33,) * 3, (0x22,) * 3, (0x11,) * 3, None)       # (None: the sheet's black stays)
KEEPER_GREENS = ((0x00, 0xDD, 0x00), (0x00, 0xBB, 0x00), (0x00, 0xAA, 0x00), (0x00, 0x77, 0x00))


def referee_shirt(idx):
    """The referee's shirt pixels in the bench sheet: each of the game's 11 referee frames, found in it."""
    s = open(os.path.join(HERE, "..", "..", "src", "clash_kit_masks.inc")).read()
    prot = [int(v, 16) for v in re.findall(r"0x[0-9A-F]{4}", s[s.index("kRefProtected"):s.index("kRefClashKit[11]")])]
    a = "kRefClashKit[11][22][16]"
    kit = [int(v) for v in re.findall(r"\d+", s[s.index(a) + len(a):])][:11 * 22 * 16]
    out = set()
    for f in range(11):
        fr = [[kit[(f * 22 + y) * 16 + x] for x in range(16)] for y in range(22)]
        sh = [[fr[y][x] == 8 and not (prot[f * 22 + y] >> x) & 1 for x in range(16)] for y in range(22)]
        hit = [(ox, oy) for oy in range(256 - 22) for ox in range(320 - 16)
               if all((3 if sh[y][x] else fr[y][x]) == idx[oy + y][ox + x]
                      for y in range(22) for x in range(16) if fr[y][x] != 0)]
        if len(hit) != 1:
            sys.exit("make_kit_overlay: referee frame %d is in the bench sheet %d times, not once" % (f, len(hit)))
        out |= {(hit[0][0] + x, hit[0][1] + y) for y in range(22) for x in range(16) if sh[y][x]}
    return out


def main():
    from PIL import Image
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("bench_sheet")
    ap.add_argument("-o", "--out", default=os.path.join(HERE, "..", "..", "bin", "mods", "component-system", "kit_overlay"))
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)

    def mask(name):
        im = Image.open(os.path.join(HERE, name)).convert("RGB")
        if im.size != (320, 256):
            sys.exit("make_kit_overlay: %s is not 320x256" % name)
        return im

    for name, src in (("CJCTEAMF", "mask_players.png"), ("CJCTEAMG", "mask_keeper.png")):
        m, ov, n = mask(src), Image.new("RGBA", (320, 256), (0, 0, 0, 0)), 0
        for y in range(256):
            for x in range(320):
                c = m.getpixel((x, y))
                if c in LEVELS:
                    ov.putpixel((x, y), c + (255,))
                    n += 1
                elif c != NONE:
                    print("  %s: %02X%02X%02X at %d,%d is no level colour: left out" % ((src,) + c + (x, y)))
        ov.save(os.path.join(args.out, name + ".png"), optimize=True)
        print("%s.png  %d pixels" % (name, n))

    sheet = Image.open(args.bench_sheet).convert("RGB")
    if sheet.size != (320, 256):
        sys.exit("make_kit_overlay: %s is not 320x256" % args.bench_sheet)
    try:
        idx = [[SHEET.index(sheet.getpixel((x, y))) for x in range(320)] for y in range(256)]
    except ValueError:
        sys.exit("make_kit_overlay: %s is not the 16-colour bench sheet" % args.bench_sheet)
    shirt = referee_shirt(idx)
    m, ov, n = mask("mask_bench.png"), Image.new("RGBA", (320, 256), (0, 0, 0, 0)), 0
    for y in range(256):
        for x in range(320):
            c, i, put = m.getpixel((x, y)), idx[y][x], None
            level = LEVELS.index(c) if c in LEVELS else -1
            if (x, y) in shirt:
                if level < 0:
                    print("  mask_bench.png: the referee's shirt at %d,%d has no level: lightest" % (x, y))
                put = LEVELS[max(level, 0)]
            elif c == NONE:
                pass
            elif level < 0:
                put = c                                     # a colour, as it is
            elif i in (15, 11):
                put = LEVELS[level]                         # a bench player's kit
            elif i in (14, 8):
                put = KEEPER_GREENS[level]                  # the bench keeper
            elif i == 3:
                put = REFEREE_TONES[level]                  # the referee's shorts and socks
            else:
                print("  mask_bench.png: a level at %d,%d, where the sheet has no kit colour: left out" % (x, y))
            if put:
                ov.putpixel((x, y), put + (255,))
                n += 1
    ov.save(os.path.join(args.out, "CJCBENCH.png"), optimize=True)
    print("CJCBENCH.png  %d pixels" % n)


if __name__ == "__main__":
    main()
