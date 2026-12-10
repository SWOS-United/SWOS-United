#!/usr/bin/env bash
#
# build_installer.sh — stage the Windows runtime tree and compile the Inno Setup
#                      installer, dist/SWOS-Setup.exe.
#
#   scripts/build_installer.sh                  # stage + compile
#   scripts/build_installer.sh --stage-only     # stage dist/windows, don't run ISCC
#   scripts/build_installer.sh --version 1.0.1  # override the version in the .iss
#   scripts/build_installer.sh --output PATH    # somewhere other than dist/SWOS-Setup.exe
#
# It does NOT build anything. bin/SWOS.exe has to exist already — build it with
#
#     scripts/build_dist.sh --only windows
#
# which is also what calls this script as its last packaging step, so a plain
# `scripts/build_dist.sh` produces the installer along with the zips.
#
# dist/ holds everything a tester is handed; dist/windows is this script's
# staging tree, packaged into dist/SWOS-Setup.exe beside the zips. Both are
# gitignored.
#
# WHY THERE IS A STAGING STEP
#
# bin/ is the SHARED data directory for every target in this tree, and the SDL
# binary chdir's into it — so it holds the Linux ELFs, the m68k SWOS2 and its
# .map, the WASM bundle, the release zips, FS-UAE .uaem sidecars, SWOS.log, and
# 24 MB of test careers under save/. A wildcard sweep of bin/ would ship all of
# it. Copying an explicit list into dist/windows first makes "what ships" one
# reviewable list (below) instead of a wildcard nobody audits, and keeps
# machine-specific paths — the Cygwin DLLs live outside the tree — out of the
# .iss.
#
# WHAT SHIPS
#
# The data list mirrors SWOS-portable.zip in scripts/build_dist.sh, which in turn
# mirrors what `make macos-app` bundles: this project's tested definition of
# "what the game needs at runtime". Keep the three in step — an installer that
# ships a different set from the zip generates bug reports that reproduce on one
# and not the other.
#
# save/ is deliberately NOT staged. Saves go to %USERPROFILE%\Documents\SWOS
# (swos_io.c), so shipping bin/save would drop 24 MB of stale test careers into
# Program Files where the game never looks for them.
#
# THE CYGWIN RUNTIME
#
# bin/SWOS.exe is a CYGWIN binary and will not start without its runtime beside
# the exe. That is FIVE DLLs, not all of which cygcheck can see — see the long
# comment above DLLS below, and keep it in step with FULL_DLLS in
# scripts/build_dist.sh so the installer and SWOS-portable.zip ship the same set.

set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT" || exit 1

# ---- machine-specific paths (override via the environment) ------------------
CYGWIN_BIN="${CYGWIN_BIN:-/mnt/c/cygwin64/bin}"
# Inno Setup 7 installs 64-bit by default (Program Files), 6 was 32-bit
# (Program Files (x86)). Both roots are searched, newest version first.
ISCC="${ISCC:-}"

STAGE_DIR="dist/windows"
ISS="packaging/windows/swos.iss"
OUTPUT="dist/SWOS-Setup.exe"
VERSION=""
STAGE_ONLY=0

# Mirrors FULL_DATA_DIRS in scripts/build_dist.sh. See "WHAT SHIPS" above.
DATA_DIRS="data grafs grafs_aga grafs_dos grafs_2020 grafs_arcade grafs_jag sound sound_dos data_json setup mods"
# The data setup's window (tools/swosdata/build.bat static): the installer runs
# it when it finishes, because the game cannot start without the player's data.
# (built under PROJECT_SETUP_PROGRAM's name since 2026-11-28 -- tools/swosdata/CMakeLists.txt --, set
#  below once the identity is read)
SETUP_EXE="${SETUP_EXE:-}"

# The project's identity (include/project_identity.h, docs/FORKING.md), read through the C
# preprocessor so a macro built from another (PROJECT_PUBLISHER PROJECT_NAME) comes out whole: the
# installer's name, publisher, web page, the setup's file name -- the one the game looks for
# beside it (src/assets_check.c) -- and a fork's own AppId. A header without one of them leaves
# the .iss's own (OpenSWOS's).
ident() {
    printf '#include "project_identity.h"\nV=%s\n' "$1" | cpp -P -w -I "$ROOT/include" - 2>/dev/null |
        sed -n 's/^V= *"\(.*\)" *$/\1/p' | head -1
}
ID_NAME="$(ident PROJECT_NAME)"
ID_PUBLISHER="$(ident PROJECT_PUBLISHER)"
ID_URL="$(ident PROJECT_URL)"
ID_SETUP="$(ident PROJECT_SETUP_PROGRAM)"
ID_APPID="$(ident PROJECT_WIN_APPID)"
case "$ID_URL" in ""|http://*|https://*) ;; *) ID_URL="https://$ID_URL" ;; esac
[ -n "$SETUP_EXE" ] || SETUP_EXE="tools/swosdata/build_win_static/bin/Release/${ID_SETUP:-openswos-setup}.exe"
SETUP_NAME="$(basename "$SETUP_EXE")"
[ -n "$ID_SETUP" ] && SETUP_NAME="$ID_SETUP.exe"
# Cygwin runtime for SWOS.exe — mirrors FULL_DLLS in build_dist.sh.
# FIVE files, and only some of them are visible to
# cygcheck on the exe:
#
#   cygwin1.dll         the Cygwin runtime
#   cygSDL2-2-0-0.dll   NOT SDL2 -- it is sdl2-compat, a ~350 KB SHIM
#   cygSDL3-0.dll       the actual SDL, dlopen'd BY that shim at runtime
#   cygiconv-2.dll      a link-time import of cygSDL3-0.dll (and of the exe since the shaders)
#   cygintl-8.dll       gettext: the static libstdc++'s locale code, in the exe since the
#                       shader compiler (a beta without it would not start, 2026-11-09)
#
# Cygwin now ships SDL2 as sdl2-compat, which implements the SDL2 API on top of
# SDL3 and loads cygSDL3-0.dll with dlopen. A dlopen is invisible to cygcheck
# and to the PE import table, so `cygcheck bin/SWOS.exe` lists only the first
# two -- and a drop built from that list fails on any machine without Cygwin
# with the shim's own message:
#
#     Failed loading SDL3 library.
#
# That is a real tester report (2026-09-07), reproduced here by running the exe
# with just those two DLLs and a PATH of C:\Windows\system32 only. Dropping
# cygiconv-2.dll gives the SAME message, because SDL3 then fails to load and the
# shim reports its own failure rather than the cause.
#
# So: cygcheck is still the right tool, but run it on cygSDL3-0.dll TOO, not
# only on the exe -- it cannot see a library that is loaded at runtime. It is
# still wrong to derive this list with `strings`, which picks up every DLL name
# mentioned anywhere, including backends SDL only ever dlopens, and lands you at
# ~14 MB of X11/pulse/codec libraries that are never loaded.
#
# NOT the SDL2.dll from a normal SDL release: that is a native MSVC/MinGW build
# with no cygwin1.dll import, and a Cygwin binary cannot load it.
DLLS="cygwin1.dll cygSDL2-2-0-0.dll cygSDL3-0.dll cygiconv-2.dll cygintl-8.dll"

usage() {
    awk 'NR >= 3 { if ($0 !~ /^#/) exit; sub(/^# ?/, ""); print }' "${BASH_SOURCE[0]}"
    cat <<EOF

Options:
      --version V     installer version (default: the AppVersion in $ISS)
      --output PATH   installer path (default: $OUTPUT)
      --stage-only    stage $STAGE_DIR and stop
  -h, --help          this text

Environment:
  ISCC          full path to ISCC.exe (default: search both Program Files roots)
  CYGWIN_BIN    where the Cygwin DLLs live (default: $CYGWIN_BIN)

Exit codes:
  0  installer written        2  bad arguments
  1  something failed         3  Inno Setup is not installed (a skip, not a fail)
EOF
}

while [ $# -gt 0 ]; do
    case "$1" in
        --version)    VERSION="$2"; shift 2 ;;
        --output)     OUTPUT="$2"; shift 2 ;;
        --stage-only) STAGE_ONLY=1; shift ;;
        -h|--help)    usage; exit 0 ;;
        *) echo "build_installer: unknown option '$1' (try --help)" >&2; exit 2 ;;
    esac
done

die() { echo "build_installer: $*" >&2; exit 1; }

# ---- prerequisites ----------------------------------------------------------
[ -f bin/SWOS.exe ] ||
    die "bin/SWOS.exe not found — build it first:
                            scripts/build_dist.sh --only windows"
[ -f "$ISS" ] || die "$ISS not found"

# ---- stage ------------------------------------------------------------------
echo "== staging $STAGE_DIR"
rm -rf "$STAGE_DIR"
mkdir -p "$STAGE_DIR" || die "cannot create $STAGE_DIR"

cp bin/SWOS.exe "$STAGE_DIR/" || die "cannot stage bin/SWOS.exe"
# The CA list the HTTPS client checks certificates with (sensiblesoccer.de's log-in, the news
# ticker): beside the game, where it looks second. Without it every request stops before it is
# sent ("[https] no CA list"); no installer shipped it until 2026-11-24.
cp bin/cacert.pem "$STAGE_DIR/" || die "cannot stage bin/cacert.pem"

# (the list checked against what the exe needs first: scripts/check_win_dlls.sh)
scripts/check_win_dlls.sh "$DLLS"
[ $? = 1 ] && die "DLLS is missing a DLL SWOS.exe needs: the installed game would not start"

DLL_OK=""
DLL_MISS=""
for d in $DLLS; do
    if [ -f "$CYGWIN_BIN/$d" ]; then
        cp "$CYGWIN_BIN/$d" "$STAGE_DIR/" || die "cannot stage $CYGWIN_BIN/$d"
        DLL_OK="$DLL_OK $d"
    else
        DLL_MISS="$DLL_MISS $d"
    fi
done
if [ -n "$DLL_MISS" ]; then
    # Not fatal — an installer without them is still useful for checking the
    # wizard — but it will produce an unlaunchable install, so say so loudly.
    echo "!! Cygwin DLLs not found in $CYGWIN_BIN:$DLL_MISS" >&2
    echo "!! the installed SWOS.exe WILL NOT START. Set CYGWIN_BIN." >&2
fi

# Only git-tracked files (scripts/stage_runtime.sh): the project's own data. The
# original game's is made from the player's copy by the setup below, and a copy
# of it in a developer's bin/ must never be packaged.
STAGED_DIRS="$(scripts/stage_runtime.sh "$STAGE_DIR" $DATA_DIRS)" || die "cannot stage bin/"
if [ -f "$SETUP_EXE" ]; then
    rm -f "$STAGE_DIR/$(basename "$SETUP_EXE")"     # (an earlier stage's, under the build's own name)
    cp "$SETUP_EXE" "$STAGE_DIR/$SETUP_NAME" || die "cannot stage $SETUP_EXE"
else
    die "no $SETUP_EXE: build it with tools/swosdata/build.bat static (the installer runs it)"
fi
# SWOS United's DLC Manager, beside the game (scripts/build_dlc_manager.sh; nothing if it was not
# built -- the .iss then makes no shortcut for it).
scripts/build_dlc_manager.sh stage-windows "$STAGE_DIR" || die "cannot stage the DLC Manager"
# The PortMaster port, for the setup's Handheld screen: it looks for portmaster/swos.zip in
# the folders above its own (build_dist.sh's portmaster target builds it before this).
if [ -f dist/portmaster/swos.zip ]; then
    unzip -Z1 dist/portmaster/swos.zip | grep -xc "Sensible World of Soccer.sh" >/dev/null ||
        die "dist/portmaster/swos.zip is not the PortMaster port (no launcher)"
    mkdir -p "$STAGE_DIR/portmaster" && cp dist/portmaster/swos.zip "$STAGE_DIR/portmaster/" ||
        die "cannot stage dist/portmaster/swos.zip"
else
    echo "build_installer: NOTE no dist/portmaster/swos.zip (scripts/build_portmaster.sh): the setup's Handheld screen will ask for it" >&2
fi
# The classic seasons, for CLASSIC CAREER's SEASON START (scripts/make_seasons_package.py ->
# dist/SWOS-United-Seasons.zip): seasons/<slug>/ beside the game (include/mods.h MODS_SEASONS_DIR).
# Not git-tracked -- their teams are their authors' -- so staged from the package, as the port is.
# SEASONS_DIR: the same folder already unpacked (seasons/<slug>/ in it), for a machine without the
# package or without unzip -- an installed game's seasons folder is one.
rm -rf "$STAGE_DIR/seasons"
if [ -n "${SEASONS_DIR:-}" ]; then
    [ -d "$SEASONS_DIR" ] || die "SEASONS_DIR: no folder $SEASONS_DIR"
    cp -r "$SEASONS_DIR" "$STAGE_DIR/seasons" || die "cannot stage $SEASONS_DIR"
    echo "-- seasons: $(find "$STAGE_DIR/seasons" -mindepth 1 -maxdepth 1 -type d | wc -l) ($SEASONS_DIR)"
elif [ -f dist/SWOS-United-Seasons.zip ]; then
    unzip -q dist/SWOS-United-Seasons.zip "seasons/*" -d "$STAGE_DIR" || die "cannot stage dist/SWOS-United-Seasons.zip"
    echo "-- seasons: $(find "$STAGE_DIR/seasons" -mindepth 1 -maxdepth 1 -type d | wc -l) (dist/SWOS-United-Seasons.zip)"
else
    echo "build_installer: NOTE no dist/SWOS-United-Seasons.zip (scripts/make_seasons_package.py): SEASON START offers 1996/97 alone" >&2
fi
# SWOS's own team databases, as released (scripts/make_originals_package.py ->
# dist/SWOS-United-Originals.zip): seasons/orig-<release>/ in the same folder, OPTIONS -> WORLD's
# ORIGINAL. Not git-tracked either (Sensible Software's teams): a seasons folder that has them
# (SEASONS_DIR, an installed game's) brings them; else the package -- --fetch keeps dist's, or
# downloads it, or makes it from swos.eu. Unpacked by Python (Cygwin has no unzip).
if ls -d "$STAGE_DIR"/seasons/orig-* >/dev/null 2>&1; then
    echo "-- originals: $(ls -d "$STAGE_DIR"/seasons/orig-* | wc -l) (with the seasons)"
elif python3 -I scripts/make_originals_package.py --fetch; then
    python3 -I -m zipfile -e dist/SWOS-United-Originals.zip "$STAGE_DIR" || die "cannot stage dist/SWOS-United-Originals.zip"
    echo "-- originals: $(ls -d "$STAGE_DIR"/seasons/orig-* | wc -l) (dist/SWOS-United-Originals.zip)"
else
    echo "build_installer: NOTE no originals (scripts/make_originals_package.py --fetch failed): WORLD's ORIGINAL offers 96/97 alone" >&2
fi
# World 2026-27, as a mod of the game's folder (mods/world2627: include/project_identity.h
# PROJECT_DEFAULT_MODS). Not git-tracked -- its squads are their authors', shipped with their
# leave -- so staged from WORLD_MOD_DIR, an installed world's mod folder (the setup's, from the
# world's package: mod.json, data_json/worlds/2627/, amiga/). Its data must be the build's
# (src/world_data.c: the fingerprint the game checks).
if [ -n "${WORLD_MOD_DIR:-}" ]; then
    [ -f "$WORLD_MOD_DIR/mod.json" ] && [ -f "$WORLD_MOD_DIR/data_json/worlds/2627/WORLD.ini" ] ||
        die "WORLD_MOD_DIR: $WORLD_MOD_DIR is not World 2026-27's mod (mod.json, data_json/worlds/2627/WORLD.ini)"
    grep -q '"id": *"world2627"' "$WORLD_MOD_DIR/mod.json" || die "WORLD_MOD_DIR: its mod.json is not world2627's"
    FP_HAVE="$(tr -d '\r' < "$WORLD_MOD_DIR/data_json/worlds/2627/WORLD.ini" | sed -n 's/^ *fingerprint *= *\([0-9a-f]*\).*/\1/p' | head -1)"
    FP_WANT="$(sed -n '/WorldData2627_DataFingerprint/,/default:/s/.*return "\([0-9a-f][0-9a-f]*\)";.*/\1/p' src/world_data.c | head -1)"
    [ -n "$FP_WANT" ] && [ "$FP_HAVE" = "$FP_WANT" ] ||
        die "WORLD_MOD_DIR: its data is ${FP_HAVE:-unknown}, this build's is ${FP_WANT:-unknown} (src/world_data.c)"
    rm -rf "$STAGE_DIR/mods/world2627"
    mkdir -p "$STAGE_DIR/mods" && cp -r "$WORLD_MOD_DIR" "$STAGE_DIR/mods/world2627" || die "cannot stage $WORLD_MOD_DIR"
    echo "-- world: World 2026-27, data $FP_HAVE ($WORLD_MOD_DIR)"
else
    echo "build_installer: NOTE no WORLD_MOD_DIR: World 2026-27 is not in the installer (the setup asks for its package)" >&2
fi
# SWOS United's title track (src/loader_intro.c: the intro plays it first), by D4XX Remixes, with
# their permission: bin/sound_dos/united_title.mp3 (git-tracked since 2026-12-07).
if [ -f bin/sound_dos/united_title.mp3 ]; then
    mkdir -p "$STAGE_DIR/sound_dos" && cp bin/sound_dos/united_title.mp3 "$STAGE_DIR/sound_dos/" ||
        die "cannot stage bin/sound_dos/united_title.mp3"
    echo "-- title track: sound_dos/united_title.mp3"
else
    echo "build_installer: NOTE no bin/sound_dos/united_title.mp3 (SWOS 2020's dlc/tmusic, daXX's Goalscoringsuperstarhero remix): the intro plays the game's own title tune" >&2
fi
# SWOS United's menu track (src/audio.c menu_mp3_start: MENU MUSIC PC, PC MENU MUSIC MP3 -- the default
# of the two rows' second), by D4XX Remixes, kept at bin/sound_dos/united_menu.mp3 as the title track is.
if [ -f bin/sound_dos/united_menu.mp3 ]; then
    mkdir -p "$STAGE_DIR/sound_dos" && cp bin/sound_dos/united_menu.mp3 "$STAGE_DIR/sound_dos/" ||
        die "cannot stage bin/sound_dos/united_menu.mp3"
    echo "-- menu track: sound_dos/united_menu.mp3"
else
    echo "build_installer: NOTE no bin/sound_dos/united_menu.mp3 (D4XX Remixes' menu track): PC MENU MUSIC MP3 plays the player's own sound_dos/menu.mp3" >&2
fi
find "$STAGE_DIR" -name .DS_Store -delete 2>/dev/null
find "$STAGE_DIR" -name '*.uaem' -delete 2>/dev/null

# The game's own updates (src/united_update.c, docs/UPDATES.md): the stage's list of files goes
# with it as update.json -- a copy without one never updates -- and the same stage as an update
# for the server, dist/update/ (windows.json and files/). UPDATE_NOTES: what the game says is new
# ('|' between lines).
rm -f "$STAGE_DIR/update.json" "$STAGE_DIR/update.pending.json"
scripts/make_update.py "$STAGE_DIR" --platform windows --out dist/update ${VERSION:+--version "$VERSION"} \
    --notes "${UPDATE_NOTES:-}" || die "cannot make the update's list of files"

echo "-- runtime: SWOS.exe$DLL_OK"
echo "-- data: $STAGED_DIRS"
echo "-- setup: $SETUP_NAME"
echo "-- identity: ${ID_NAME:-default name}, publisher ${ID_PUBLISHER:-default}, ${ID_URL:-default page}${ID_APPID:+, AppId $ID_APPID}"
echo "-- staged $(du -sh "$STAGE_DIR" 2>/dev/null | cut -f1) in $STAGE_DIR"

[ "$STAGE_ONLY" = 1 ] && { echo "-- --stage-only: not compiling"; exit 0; }

# ---- find ISCC --------------------------------------------------------------
# ISCC.exe is a Windows program; from WSL it is reached through interop, which
# means every path handed to it must be a WINDOWS path (wslpath -w). Inside
# Cygwin/MSYS it is just an exe on a normal path.
# Any drive (an Inno Setup on D: was not found until 2026-12-08), as WSL (/mnt/c), Cygwin
# (/cygdrive/c) and MSYS (/c) name it.
if [ -z "$ISCC" ]; then
    for v in 6 7; do   # the newest version last, so 7 wins wherever it is (an old 6 beside it
                       # under "Program Files (x86)" was taken, and cannot read the .iss: 2026-12-08)
        for drv in /mnt/[a-z] /cygdrive/[a-z] /[a-z]; do
            for pf in "$drv/Program Files" "$drv/Program Files (x86)"; do
                [ -x "$pf/Inno Setup $v/ISCC.exe" ] && ISCC="$pf/Inno Setup $v/ISCC.exe"
            done
        done
    done
fi

# Exit 3, not 1: "Inno Setup isn't installed on this machine" is a SKIP, not a
# failure. scripts/build_dist.sh tells them apart by this code, so a drop built
# somewhere without Inno Setup still reports success for everything else.
if [ -z "$ISCC" ] || [ ! -x "$ISCC" ]; then
    echo ""
    echo "-- staged $STAGE_DIR, but Inno Setup was not found, so no installer"
    echo "   was compiled. Get it from https://jrsoftware.org/isdl.php, or point"
    echo "   ISCC at it:"
    echo ""
    echo "     ISCC='/mnt/c/Program Files/Inno Setup 7/ISCC.exe' $0"
    echo ""
    exit 3
fi

# ---- compile ----------------------------------------------------------------
echo ""
echo "== compiling $OUTPUT"
echo "-- ISCC: $ISCC"

ISS_ARG="$ISS"
if command -v wslpath >/dev/null 2>&1; then
    ISS_ARG="$(wslpath -w "$ROOT/$ISS" 2>/dev/null || echo "$ISS")"
fi

# A fork with an AppId of its own names each install by the commit its game is (the build stamp,
# include/swos_build.h: "SWOS United 4cf61487" in the uninstall list); OpenSWOS keeps the .iss's
# version. --version wins over both.
if [ -z "$VERSION" ] && [ -n "$ID_APPID" ]; then
    VERSION="$(sed -n 's/^#define SWOS_BUILD_ID  *"\(.*\)"/\1/p' include/swos_build.h 2>/dev/null)"
fi
ISCC_ARGS=(/Q)
[ -n "$VERSION" ]      && ISCC_ARGS+=("/DAppVersion=$VERSION")
[ -n "$ID_NAME" ]      && ISCC_ARGS+=("/DAppName=$ID_NAME")
[ -n "$ID_PUBLISHER" ] && ISCC_ARGS+=("/DAppPublisher=$ID_PUBLISHER")
[ -n "$ID_URL" ]       && ISCC_ARGS+=("/DAppURL=$ID_URL")
[ -n "$ID_APPID" ]     && ISCC_ARGS+=("/DAppIdGuid=$ID_APPID")
ISCC_ARGS+=("/DSetupExeName=$SETUP_NAME")

rm -f "$OUTPUT"
# /Q is quiet-but-not-silent: errors still print. Anything ISCC writes to stdout
# on a good run is noise we don't want in the build_dist summary.
"$ISCC" "${ISCC_ARGS[@]}" "$ISS_ARG"
RC=$?

# ISCC writes dist\SWOS-Setup.exe (OutputDir + OutputBaseFilename in the .iss).
# --output only has to move it if the caller asked for somewhere else.
BUILT="dist/SWOS-Setup.exe"
if [ "$RC" != 0 ]; then
    echo "-- FAIL: ISCC exited $RC" >&2
    exit "$RC"
fi
if [ ! -f "$BUILT" ]; then
    echo "-- FAIL: ISCC reported success but $BUILT is not there" >&2
    exit 1
fi
if [ "$OUTPUT" != "$BUILT" ]; then
    mkdir -p "$(dirname "$OUTPUT")"
    mv "$BUILT" "$OUTPUT" || die "cannot move $BUILT to $OUTPUT"
fi

echo "-- OK: $OUTPUT"
ls -l --time-style='+%Y-%m-%d %H:%M' "$OUTPUT" 2>/dev/null |
    awk '{ printf "   %s bytes  %s %s\n", $5, $6, $7 }'
exit 0
