#!/usr/bin/env bash
# stage_runtime.sh DEST DIR... -- copy the git-TRACKED files of bin/DIR... into DEST.
#
#   scripts/stage_runtime.sh dist/windows data grafs_aga sound_dos setup
#
# Every drop (SWOS-portable.zip, the Windows installer, the Amiga drawer, the macOS
# .app) is staged through this, and only tracked files go in. bin/ is also the
# working folder every target runs from, so it can hold anything a developer put
# there -- above all the original game's data, which OpenSWOS does not ship: the
# player's own copy is turned into it by tools/swosdata, into the assets folder.
# Staging from `git ls-files` rather than the folder means a local copy of that
# data, a save, a log or a test zip can never ride along into a release.
#
# A mod the game hides (include/project_identity.h PROJECT_HIDDEN_MODS: never listed, never turned
# on) is left out of every drop: files no player could use. Its folder stays in the tree.
#
# Paths keep their place under bin/ (bin/grafs_aga/X -> DEST/grafs_aga/X). A DIR
# with nothing tracked is skipped and named on stderr. Prints the DIRs staged.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
[ $# -ge 2 ] || { echo "usage: $0 DEST DIR..." >&2; exit 2; }
DEST="$1"; shift
case "$DEST" in /*) ;; *) DEST="$PWD/$DEST" ;; esac
mkdir -p "$DEST"

# (read through the C preprocessor, as build_installer.sh reads the identity)
# (Read from the #define itself, no compiler: macOS's cpp took no stdin `-` and, under set -e with
#  its errors hidden, stopped this script before it copied anything -- SWOS.app shipped without
#  its data, 2026-12-08.)
HIDDEN="$(sed -n 's/^#define[[:space:]]*PROJECT_HIDDEN_MODS[[:space:]]*"\([^"]*\)".*/\1/p' \
          "$ROOT/include/project_identity.h" | head -1 | tr ',' ' ')"
if [ -z "$HIDDEN" ] && grep -q 'PROJECT_HIDDEN_MODS[[:space:]]*"[^"]' "$ROOT/include/project_identity.h"; then
    echo "stage_runtime: cannot read PROJECT_HIDDEN_MODS from include/project_identity.h" >&2
    exit 1
fi
EXCLUDE=(':(exclude)data_json/worlds/*/mod/*')
for m in $HIDDEN; do
    EXCLUDE+=(":(exclude)mods/$m/*")
done

cd "$ROOT/bin"
STAGED=""
for d in "$@"; do
    n=0
    while IFS= read -r -d '' f; do
        mkdir -p "$DEST/$(dirname "$f")"
        cp "$f" "$DEST/$f"
        n=$((n + 1))
    # (a world's sources -- the importer's, not the game's -- left out. Anchored at data_json/worlds/:
    #  the old ':!:*/worlds/*/mod/*' also dropped every file of a nested DIR such as
    #  data_json/menus/openswos, so the Amiga drawer went out without its MODES menu.)
    done < <(git ls-files -z -- "$d" "${EXCLUDE[@]}")
    if [ "$n" -gt 0 ]; then STAGED="$STAGED $d"
    else echo "stage_runtime: nothing tracked in bin/$d" >&2; fi
done
echo "${STAGED# }"
