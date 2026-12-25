#!/usr/bin/env bash
# stage_ogxbox.sh DEST [ASSETS] -- the folder that goes onto an original Xbox (docs/OGXBOX.md).
#
#   scripts/stage_ogxbox.sh dist/SWOSU ~/.swosunited/assets
#
# The built bin-ogxbox/default.xbe with its picture, the game's own files (stage_runtime.sh: only
# tracked ones) and, when given, ASSETS: the data SWOS United Setup made from the player's copy of
# the game. That is the original game's: for your own console, never to be passed on.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
[ $# -ge 1 ] && [ $# -le 2 ] || { echo "usage: $0 DEST [ASSETS]" >&2; exit 2; }
DEST="$1"
XBE="$ROOT/bin-ogxbox/default.xbe"
[ -f "$XBE" ] || { echo "stage_ogxbox: no $XBE -- make -f Makefile.ogxbox first" >&2; exit 1; }
[ $# -lt 2 ] || [ -f "$2/ASSETS.ini" ] || { echo "stage_ogxbox: $2 has no ASSETS.ini -- not Setup's assets folder" >&2; exit 1; }

mkdir -p "$DEST"
bash "$ROOT/scripts/stage_runtime.sh" "$DEST" data data_json grafs grafs_aga mods sound sound_dos
python3 "$ROOT/scripts/ogxbox_backgrounds.py" "$DEST/data/backgrounds"     # (66 MB decoded otherwise)
cp "$XBE" "$ROOT/packaging/ogxbox/default.tbn" "$ROOT/packaging/ogxbox/cacert.pem" "$DEST/"
if [ $# -eq 2 ]; then
    mkdir -p "$DEST/assets"
    cp -RL "$2/." "$DEST/assets/"
fi

# The Xbox's file system takes names of 42 characters; FTP would stop at a longer one.
find "$DEST" -type f | while IFS= read -r f; do
    n="$(basename "$f")"
    if [ "${#n}" -gt 42 ]; then
        echo "left out, its name is too long for the Xbox: $n"
        rm -f "$f"
    fi
done
