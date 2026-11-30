#!/usr/bin/env bash
# make_loader_logos.sh -- SWOS United's loader pictures (Playa, 2026-11-20), in place of the game's:
#   bin/grafs_aga/SWOSUNTD.RAW  the title picture (loader1.raw's place, src/loader_intro.c TITLE_PICTURE):
#                               packaging/intro/swos-united-logo.png (scripts/make_intro_logo.py: built on
#                               this picture's pixels, put in 1:1), "PRESS (fire button) TO START" under it
#                               (packaging/intro/fire-button.png)
#   bin/grafs_aga/POWERED.RAW   the disk pictures (olddisk1/disk22's place, src/SWOS.c): POWERED BY in
#                               the menu font over packaging/intro/openswos-logo.png, the disk's height
# Centred on x 168: the game shows a 352-wide loader picture's first 336 columns (SCREEN_WIDTH),
# centred on the screen -- so the menus' picture behind them (its circle) is centred there too.
# Both are the project's own and tracked; an OCS build keeps the game's. Needs tools/swosdata built
# (tools/swosdata/build.sh: libswosdata.a) and bin/grafs_aga/CHARSET.RAW (the setup's) for the font.
# Previews go to build/loader_logos/.
set -euo pipefail
cd "$(dirname "$0")/.."
LIB=tools/swosdata/build/libswosdata.a
[ -f "$LIB" ] || { echo "make_loader_logos: build tools/swosdata first ($LIB)" >&2; exit 1; }
[ -f bin/grafs_aga/CHARSET.RAW ] || { echo "make_loader_logos: no bin/grafs_aga/CHARSET.RAW (run the data setup)" >&2; exit 1; }
OUT=build/loader_logos
mkdir -p "$OUT"
gcc -O2 -o "$OUT/make_loader_logos" scripts/make_loader_logos.c -Ithird_party/swosgfx/lib -Ithird_party/stb_image \
    -Iinclude "$LIB" -lm
# (the logo 1:1 -- 127x136 once its black edge is trimmed, the caption's 19 rows added to the height: a
#  size of make_intro_logo.py's own, never resampled (2026-11-26); under it "PRESS (fire) TO START" in POWERED
#  BY's font, the fire button 11 tall; the two on the screen's middle -- Playa, 2026-11-23. The
#  button is drawn pixel for pixel in the palette's own colours (2026-11-25), which are kept as
#  they are. The caption's ink and the button's red in entries 31 and 128, white and red like
#  theirs and the logo's never: src/loader_intro.c title_glow pulses them)
"$OUT/make_loader_logos" packaging/intro/swos-united-logo.png bin/grafs_aga/SWOSUNTD.RAW "$OUT/swosuntd.png" \
    168 136 127 155 0 "PRESS () TO START" bin/grafs_aga/CHARSET.RAW 0 1 packaging/intro/fire-button.png 11 31 128
# (LOGO_OWN_BLACK: the logo's clear ground alone is the background -- its black edge and lines stay black)
# (the logo's globe on the screen's middle, 168,136 -- the middle of the ball in the menus' picture
#  behind it: the globe is the whole of the logo, 135x114 here, so the logo's middle is its; the
#  caption's 10 rows above it put the two's middle 5 rows higher, at 131)
LOGO_OWN_BLACK=1 "$OUT/make_loader_logos" packaging/intro/openswos-logo.png bin/grafs_aga/POWERED.RAW "$OUT/powered.png" \
    168 131 200 124 1 "POWERED BY" bin/grafs_aga/CHARSET.RAW
