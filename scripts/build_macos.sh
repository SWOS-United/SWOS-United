#!/usr/bin/env bash
#
# build_macos.sh — build the macOS .app and its DMG. On a Mac it builds HERE, in this
#                  checkout; from Linux/WSL it drives a Mac over ssh (MAC_HOST) and
#                  brings the archives back into this checkout's dist/.
#
#   scripts/build_macos.sh                # tester build -> both archives below
#   scripts/build_macos.sh --release      # public build (stock injuries + cards)
#   scripts/build_macos.sh --no-pull      # build the Mac's tree as-is
#
# What comes back:
#   dist/OpenSWOS-macOS.dmg  THE Mac download: SWOS.app with OpenSWOS Setup inside it
#                            (Contents/Helpers), the setup and SWOS United's DLC Manager
#                            beside it, SDL2.framework, the PortMaster port
#                            (this machine's dist/portmaster/swos.zip) and the classic
#                            seasons (dist/SWOS-United-Seasons.zip) -- drag it to
#                            Applications; its first start makes the game data. Signed with a
#                            Developer ID, notarized and stapled when the Mac has the keychain
#                            scripts/macos_signing_setup.sh makes (docs/MACOS_BUILD.md)
#   dist/SWOS-macOS-app.zip  the same app, zipped (itch.io's channel, older links)
#   dist/SWOS-macOS.zip      the universal binary alone — needs SDL2 installed
#                            system-wide, since the framework ships in the .app
#
# and the Mac's part of <project>-Setup.zip, which scripts/build_setup_zip.sh packs
# with the Windows and Linux setups (not handed out on its own):
#   dist/<project>-Setup-macOS.zip   macOS/ with <project> Setup.app and swosdata
#   dist/<project>-Setup-macOS.commit the commit it was built from
#
# They land in dist/ beside build_dist.sh's archives, and are packed into the
# MAC'S dist/ too — the Mac is a checkout of this same repo, so it follows the
# same rule: bin/ is the runtime tree, dist/ is what a tester is handed.
#
# macOS is the one target scripts/build_dist.sh cannot produce: `make macos-app`
# hard-fails unless `uname -s` is Darwin and there is no cross-compile path. So
# this script drives a real Mac instead, and defaults to the SAME flags
# build_dist.sh uses so a drop is uniform across platforms:
#
#   SWOS_TEST_RULES=1               (tester build; --release turns it off)
#   SWOS_SAVE_FORMAT_JSON_VERIFY=0  (the Makefile's `?= 0` is inside the WASM
#                                    branch, so this defaults ON otherwise)
#
# It `git pull --ff-only`s first and PRINTS THE COMMIT IT BUILT. On 2026-08-17 a
# tester reported a bug fixed on the HTML build and still present on macOS; the
# cause was that the Mac was two commits behind, not anything Darwin-specific.
# Use --no-pull only when you deliberately want the Mac's working tree.
#
# The bundle is packed with `ditto -c -k --sequesterRsrc --keepParent`, NOT
# `zip -r`. SWOS.app/Contents/Frameworks/SDL2.framework is built out of symlinks
# (Versions/Current, and the top-level SDL2 -> Versions/Current/SDL2); plain zip
# follows them, which both bloats the archive and produces a bundle that fails
# to load. ditto preserves symlinks and resource forks.
#
# Overrides: MAC_HOST, MAC_PATH, MAC_ZIP. With no MAC_HOST on a Mac, everything runs
# locally (MAC_PATH is this checkout, nothing is copied); elsewhere MAC_HOST is required.

set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT" || exit 1

MAC_HOST="${MAC_HOST:-}"
LOCAL=0
if [ -z "$MAC_HOST" ]; then
    [ "$(uname -s)" = Darwin ] ||
        { echo "build_macos: not a Mac -- set MAC_HOST=<user@mac> (and MAC_PATH) to build on one over ssh" >&2; exit 2; }
    LOCAL=1
    MAC_PATH="$ROOT"
fi
MAC_PATH="${MAC_PATH:-~/SWOS-United}"
MAC_ZIP="${MAC_ZIP:-SWOS-macOS-app.zip}"
MAC_ZIP_BIN="${MAC_ZIP_BIN:-SWOS-macOS.zip}"

JOBS=""
NOINJ=1
DO_PULL=1

usage() {
    awk 'NR >= 3 { if ($0 !~ /^#/) exit; sub(/^# ?/, ""); print }' "${BASH_SOURCE[0]}"
    cat <<EOF

Options:
  -j, --jobs N     parallel make jobs (default: the Mac's core count)
      --release    PUBLIC build: the testers' no-injuries setting compiled out
                   (default is a tester build, SWOS_TEST_RULES=1)
      --no-pull    don't git pull on the Mac first
  -h, --help       this text

Environment:
  MAC_HOST   ssh target      (unset on a Mac: build locally in this checkout)
  MAC_PATH   remote checkout (default: ~/SWOS-United; locally, this checkout)
  MAC_ZIP    .app archive    (default: $MAC_ZIP)
  MAC_ZIP_BIN binary archive  (default: $MAC_ZIP_BIN)
EOF
}

while [ $# -gt 0 ]; do
    case "$1" in
        -j|--jobs)  JOBS="$2"; shift 2 ;;
        --release)  NOINJ=0; shift ;;
        --no-pull)  DO_PULL=0; shift ;;
        -h|--help)  usage; exit 0 ;;
        *) echo "build_macos: unknown option '$1' (try --help)" >&2; exit 2 ;;
    esac
done

MAKE_FLAGS="SWOS_SAVE_FORMAT_JSON_VERIFY=0"
if [ "$NOINJ" = 1 ]; then MAKE_FLAGS="$MAKE_FLAGS SWOS_TEST_RULES=1"; else MAKE_FLAGS="$MAKE_FLAGS SWOS_TEST_RULES=0"; fi

banner() { echo ""; echo "======================================================================"; echo "== $*"; echo "======================================================================"; }

LOG="$(mktemp -t swos-macos-build.XXXXXX)"
trap 'rm -f "$LOG"' EXIT

if [ "$LOCAL" = 1 ]; then
banner "preflight: local build in $MAC_PATH"
else
banner "preflight: $MAC_HOST"
if ! ssh -o BatchMode=yes -o ConnectTimeout=10 "$MAC_HOST" true 2>/dev/null; then
    echo "build_macos: cannot ssh to $MAC_HOST with key auth." >&2
    echo "  Check the Mac is awake and reachable, and that your key is in its" >&2
    echo "  ~/.ssh/authorized_keys (ssh-copy-id $MAC_HOST)." >&2
    exit 1
fi
echo "-- ssh OK"
fi

# The PortMaster port (built HERE: scripts/build_dist.sh's portmaster target, dist/portmaster/swos.zip)
# goes into the app zip's OpenSWOS/portmaster/, where the setup's Handheld screen finds it
# (it looks for portmaster/swos.zip in the folders above its own). Sent as
# dist/portmaster-swos.zip on the Mac; with none here, the Mac's old one is removed, so a
# stale port is never packed.
if [ -f dist/portmaster/swos.zip ]; then
    unzip -Z1 dist/portmaster/swos.zip | grep -xc "Sensible World of Soccer.sh" >/dev/null ||
        { echo "-- FAIL: dist/portmaster/swos.zip is not the PortMaster port (no launcher)"; exit 1; }
    if [ "$LOCAL" = 1 ]; then mkdir -p dist && cp dist/portmaster/swos.zip dist/portmaster-swos.zip
    else ssh "$MAC_HOST" "mkdir -p $MAC_PATH/dist" && scp -q dist/portmaster/swos.zip "$MAC_HOST:$MAC_PATH/dist/portmaster-swos.zip"; fi ||
        { echo "-- FAIL: sending dist/portmaster/swos.zip to the Mac"; exit 1; }
    echo "-- PortMaster port: dist/portmaster/swos.zip sent"
else
    if [ "$LOCAL" = 1 ]; then rm -f dist/portmaster-swos.zip; else ssh "$MAC_HOST" "rm -f $MAC_PATH/dist/portmaster-swos.zip"; fi
    echo "build_macos: NOTE no dist/portmaster/swos.zip (scripts/build_dist.sh --only portmaster): the app zip's setup will ask for it" >&2
fi

# The classic seasons, for CLASSIC CAREER's SEASON START (scripts/make_seasons_package.py ->
# dist/SWOS-United-Seasons.zip), go into SWOS.app/Contents/Resources/seasons/ -- the game's working
# folder on the Mac (src/main.c), where it looks for them (include/mods.h MODS_SEASONS_DIR), as the
# Windows installer lays them beside SWOS.exe. Not git-tracked (their teams are their authors'), so
# sent like the port; with none here, the Mac's old copy is removed and SEASON START offers 96/97 alone.
if [ -f dist/SWOS-United-Seasons.zip ]; then
    unzip -Z1 dist/SWOS-United-Seasons.zip | grep -c '^seasons/[^/]*/mod\.json$' >/dev/null ||
        { echo "-- FAIL: dist/SWOS-United-Seasons.zip holds no seasons/<slug>/mod.json"; exit 1; }
    if [ "$LOCAL" != 1 ]; then
        ssh "$MAC_HOST" "mkdir -p $MAC_PATH/dist" && scp -q dist/SWOS-United-Seasons.zip "$MAC_HOST:$MAC_PATH/dist/SWOS-United-Seasons.zip" ||
            { echo "-- FAIL: sending dist/SWOS-United-Seasons.zip to the Mac"; exit 1; }
    fi
    echo "-- seasons: dist/SWOS-United-Seasons.zip"
else
    [ "$LOCAL" = 1 ] || ssh "$MAC_HOST" "rm -f $MAC_PATH/dist/SWOS-United-Seasons.zip"
    echo "build_macos: NOTE no dist/SWOS-United-Seasons.zip (scripts/make_seasons_package.py): SEASON START offers 1996/97 alone" >&2
fi
# SWOS's own team databases (scripts/make_originals_package.py -> dist/SWOS-United-Originals.zip),
# into SWOS.app/Contents/Resources/originals/: OPTIONS -> WORLD's ORIGINAL, 96/97's own among them. --fetch keeps dist's, or downloads
# it, or makes it from swos.eu.
python3 -I scripts/make_originals_package.py --fetch ||
    echo "build_macos: make_originals_package.py --fetch failed" >&2
if [ -f dist/SWOS-United-Originals.zip ]; then
    if [ "$LOCAL" != 1 ]; then
        ssh "$MAC_HOST" "mkdir -p $MAC_PATH/dist" && scp -q dist/SWOS-United-Originals.zip "$MAC_HOST:$MAC_PATH/dist/SWOS-United-Originals.zip" ||
            { echo "-- FAIL: sending dist/SWOS-United-Originals.zip to the Mac"; exit 1; }
    fi
    echo "-- originals: dist/SWOS-United-Originals.zip"
else
    [ "$LOCAL" = 1 ] || ssh "$MAC_HOST" "rm -f $MAC_PATH/dist/SWOS-United-Originals.zip"
    echo "build_macos: NOTE no dist/SWOS-United-Originals.zip (scripts/make_originals_package.py): 96/97 from the setup alone" >&2
fi

# SWOS United's title track (src/loader_intro.c: the intro plays it first): daXX's remix of
# Goalscoring Superstar Hero, from SWOS 2020's music DLC (tmusic), kept at bin/sound_dos/united_title.mp3
# -- not git-tracked (it is its author's), so `make macos-app` (git-tracked files only) leaves it out
# and it is added to the app below, as build_installer.sh stages it for Windows. Sent to a remote Mac's
# bin/sound_dos like the seasons.
if [ -f bin/sound_dos/united_title.mp3 ]; then
    if [ "$LOCAL" != 1 ]; then
        ssh "$MAC_HOST" "mkdir -p $MAC_PATH/bin/sound_dos" && scp -q bin/sound_dos/united_title.mp3 "$MAC_HOST:$MAC_PATH/bin/sound_dos/united_title.mp3" ||
            { echo "-- FAIL: sending bin/sound_dos/united_title.mp3 to the Mac"; exit 1; }
    fi
    echo "-- title track: bin/sound_dos/united_title.mp3"
else
    echo "build_macos: NOTE no bin/sound_dos/united_title.mp3 (SWOS 2020's dlc/tmusic, daXX's Goalscoringsuperstarhero remix): the intro plays the game's own title tune" >&2
fi

banner "build on ${MAC_HOST:-this Mac}:$MAC_PATH"
# ssh does NOT preserve argv boundaries: it concatenates its arguments into a
# single command string that the REMOTE shell re-splits. So "$MAKE_FLAGS" (two
# words) would arrive as two arguments and shift everything after it — which is
# how `-j` once received a make variable ("SWOS_TEST_NO_INJURIES_CARDS=1", as it was). printf %q quotes each
# argument for re-input to the remote bash. The tilde in MAC_PATH survives as a
# literal (%q escapes it, the remote parser strips the backslash) and is expanded
# by the `eval cd` below.
REMOTE_ARGV="$(printf ' %q' "$MAC_PATH" "$MAKE_FLAGS" "$JOBS" "$MAC_ZIP" "$DO_PULL" "$MAC_ZIP_BIN")"
# Locally the same script runs under bash with the same arguments, no ssh.
run_build() {
    if [ "$LOCAL" = 1 ]; then bash -s -- "$MAC_PATH" "$MAKE_FLAGS" "$JOBS" "$MAC_ZIP" "$DO_PULL" "$MAC_ZIP_BIN"
    else ssh "$MAC_HOST" "bash -s --$REMOTE_ARGV"; fi
}
run_build 2>&1 <<'REMOTE' | tee "$LOG"
set -uo pipefail
REPO="$1"; FLAGS="$2"; JOBS="$3"; ZIP="$4"; DO_PULL="$5"; ZIPBIN="$6"

eval cd "$REPO" || { echo "!! no checkout at $REPO"; exit 1; }
[ -n "$JOBS" ] || JOBS="$(sysctl -n hw.ncpu 2>/dev/null || echo 4)"
# The project's name (include/project_identity.h, docs/FORKING.md): the setup's app is
# "<name> Setup.app" -- the one the game looks for in Contents/Helpers (src/assets_check.c) --
# and the DMG, its volume and its folder are named after it.
PNAME="$(sed -n 's/^#define PROJECT_NAME  *"\([^"]*\)".*/\1/p' include/project_identity.h | head -1)"
[ -n "$PNAME" ] || { echo "!! cannot read PROJECT_NAME from include/project_identity.h"; exit 1; }
SETUP="$PNAME Setup"

if [ "$DO_PULL" = 1 ]; then
    echo "== git pull --ff-only"
    git pull --ff-only || { echo "!! pull failed (diverged? use --no-pull)"; exit 1; }
    # third_party/ggpo-x is a submodule, and a plain pull does NOT move it: the
    # Mac would build the commit it was told to build with the WRONG GGPO, which
    # is the same class of trap as the stale checkout this script already
    # guards against -- and quieter, because it still compiles.
    git submodule update --init --recursive || {
        echo "!! submodule update failed"; exit 1; }
fi
echo "== HEAD: $(git log -1 --format='%h %ad %s' --date=short)"
DIRTY="$(git status --porcelain --untracked-files=no)"
[ -n "$DIRTY" ] && { echo "== WARNING: tracked files modified — this build is NOT $(git rev-parse --short HEAD) exactly:"; echo "$DIRTY"; }

# An ssh command gets the system's PATH alone, without Homebrew's. macos-app builds the app's own
# SDL2 (scripts/build_sdl2_macos.sh), which needs cmake; the data setup below needs it too.
export PATH="/opt/homebrew/bin:/usr/local/bin:$HOME/.cargo/bin:$PATH"
command -v cmake >/dev/null || { echo "!! cmake is not installed on the Mac (brew install cmake)"; exit 1; }

echo "== make macos-app $FLAGS -j$JOBS"
# macos-app depends on macos-universal, which runs `make clean` between the
# x86_64 and arm64 slices itself — no manual clean needed. Command-line
# variables reach those recursive sub-makes via MAKEFLAGS.
make macos-app $FLAGS -j"$JOBS" || { echo "!! make macos-app failed"; exit 1; }

[ -d bin/SWOS.app ] || { echo "!! bin/SWOS.app was not produced"; exit 1; }
echo "== lipo: $(lipo -info bin/SWOS.app/Contents/MacOS/SWOS 2>&1)"

# The data setup (tools/swosdata): OpenSWOS ships none of the original game's
# data, so a Mac player needs it to play at all. Both halves are universal, like
# the game: the window, "OpenSWOS Setup.app", links a static Slint built for arm64
# and x86_64 (tools/swosdata/build_slint_macos.sh, once per Mac); the command line,
# swosdata, is plain C, built per slice and joined with lipo.
echo "== data setup: swosdata (universal) + $SETUP.app"
for a in arm64 x86_64; do
    make -C tools/swosdata OUT="build-$a" ARCHFLAGS="-arch $a -mmacosx-version-min=11.0" \
        "build-$a/swosdata" >/dev/null || { echo "!! swosdata ($a) failed"; exit 1; }
done
mkdir -p tools/swosdata/build &&
    lipo -create -output tools/swosdata/build/swosdata-universal \
         tools/swosdata/build-arm64/swosdata tools/swosdata/build-x86_64/swosdata ||
    { echo "!! lipo swosdata failed"; exit 1; }
( cd tools/swosdata && ./build.sh static >/dev/null ) || { echo "!! $SETUP.app failed"; exit 1; }
SETUP_APP="tools/swosdata/build-app-static/bin/$SETUP.app"
[ -d "$SETUP_APP" ] || { echo "!! $SETUP_APP was not produced"; exit 1; }
echo "== setup lipo: $(lipo -archs "$SETUP_APP/Contents/MacOS/$SETUP" 2>&1)"
case "$(lipo -archs "$SETUP_APP/Contents/MacOS/$SETUP" 2>/dev/null)" in
    *arm64*x86_64*|*x86_64*arm64*) ;;
    *) echo "!! $SETUP is not universal"; exit 1 ;;
esac

# SWOS United's DLC Manager (tools/dlc-manager), beside the game in the DMG and the app zip, for
# this Mac's own processor (an Intel Mac's runs on Apple Silicon through Rosetta). Required: a
# missing toolchain (exit 3) stops the drop too -- the DMG of 2026-12-08 went out without it, and
# only a line in the log said so.
echo "== DLC Manager (scripts/build_dlc_manager.sh macos)"
scripts/build_dlc_manager.sh macos; DLCM_RC=$?
[ "$DLCM_RC" = 0 ] || { echo "!! DLC Manager not built (exit $DLCM_RC; 3 = a tool is missing, above): the DMG must have it"; exit 1; }

mkdir -p dist
# ONE app (2026-11-14): SWOS.app with OpenSWOS Setup inside it, in Contents/Helpers (where a signed
# bundle keeps the apps it carries), and the PortMaster port in Contents/Resources/portmaster/ --
# a player drags the one app to Applications, and its first start makes the game data unattended
# (the no-data box's Make Game Data: the setup with --headless; src/assets_check.c).
WORK="$(mktemp -d)"
DMGROOT="$WORK/$PNAME"
APP="$DMGROOT/SWOS.app"
mkdir -p "$DMGROOT" &&
    ditto bin/SWOS.app "$APP" &&
    mkdir -p "$APP/Contents/Helpers" &&
    ditto "$SETUP_APP" "$APP/Contents/Helpers/$SETUP.app" &&
    { [ ! -f dist/portmaster-swos.zip ] ||
      { mkdir -p "$APP/Contents/Resources/portmaster" &&
        cp dist/portmaster-swos.zip "$APP/Contents/Resources/portmaster/swos.zip"; }; } &&
    rm -rf "$APP/Contents/Resources/seasons" &&
    { [ ! -f dist/SWOS-United-Seasons.zip ] ||
      unzip -q dist/SWOS-United-Seasons.zip 'seasons/*' -d "$APP/Contents/Resources"; } &&
    rm -rf "$APP/Contents/Resources/originals" &&
    { [ ! -f dist/SWOS-United-Originals.zip ] ||
      unzip -q dist/SWOS-United-Originals.zip 'originals/*' -d "$APP/Contents/Resources"; } &&
    { [ ! -f bin/sound_dos/united_title.mp3 ] ||
      { mkdir -p "$APP/Contents/Resources/sound_dos" &&
        cp bin/sound_dos/united_title.mp3 "$APP/Contents/Resources/sound_dos/"; }; } &&
    xattr -cr "$APP" ||
    { echo "!! assembling the app failed"; exit 1; }
# SWOS United's DLC Manager beside SWOS.app (in the DMG and the zip), signed with the rest below.
scripts/build_dlc_manager.sh stage-macos "$DMGROOT" || { echo "!! staging the DLC Manager failed"; exit 1; }
DLCM_APP="$DMGROOT/SWOS United DLC Manager.app"
[ -d "$DLCM_APP" ] || { echo "!! no DLC Manager staged: the DMG must have it"; exit 1; }
xattr -cr "$DLCM_APP"

# Signing (docs/MACOS_BUILD.md, "Signing and notarizing"): with the Developer ID keychain that
# scripts/macos_signing_setup.sh made on this Mac, every piece is signed from the inside out with
# the hardened runtime and a timestamp, and the DMG is notarized and stapled. Without it, an
# ad-hoc signature (the app opens with right-click -> Open) and no notarization.
SIGNDIR="$HOME/.openswos-signing"
KC="$HOME/Library/Keychains/openswos-signing.keychain-db"
NOTARY=0
if [ -f "$SIGNDIR/keychain.pass" ] && [ -f "$SIGNDIR/identity" ] && [ -f "$KC" ]; then
    security unlock-keychain -p "$(cat "$SIGNDIR/keychain.pass")" "$KC" || { echo "!! cannot unlock $KC"; exit 1; }
    # The signing keychain FIRST in the search list while we sign, the old order back on exit.
    # When the same Developer ID key is also in the login keychain (imported from Xcode, say),
    # codesign takes the login copy, and over ssh the login keychain is locked: every signature
    # fails with errSecInternalComponent, though it works in Terminal on the Mac itself.
    OLD_KCS=()
    while IFS= read -r k; do k="${k//\"/}"; k="${k#"${k%%[![:space:]]*}"}"; [ -n "$k" ] && OLD_KCS+=("$k"); done \
        < <(security list-keychains -d user)
    REST=(); for k in "${OLD_KCS[@]}"; do [ "$k" = "$KC" ] || REST+=("$k"); done
    security list-keychains -d user -s "$KC" "${REST[@]}"
    trap 'security list-keychains -d user -s "${OLD_KCS[@]}"' EXIT
    ID="$(cat "$SIGNDIR/identity")"
    SIGN=(codesign --force --options runtime --timestamp --keychain "$KC" --sign "$ID")
    NOTARY=1
    echo "== signing with $ID"
else
    ID="-"
    SIGN=(codesign --force --sign -)
    echo "== WARNING: no signing keychain on this Mac (scripts/macos_signing_setup.sh): ad-hoc signed, NOT notarized"
fi
sign() { "${SIGN[@]}" "$@" >/dev/null 2>"$WORK/sign.err" || { echo "!! codesign $*:"; cat "$WORK/sign.err"; exit 1; }; }
# The in-game update (src/united_update.c, "the Mac"; docs/UPDATES.md): a signed, notarized app carries
# a marker -- its version and this serial -- written now, before it is signed; after stapling, the
# finished app is listed with the same serial into dist/update-macos (brought into dist/update below).
# An ad-hoc app has none: it cannot check a new one's signature against its own.
UPDATE_SERIAL=""
if [ "$NOTARY" = 1 ]; then
    UPDATE_SERIAL="$(date -u +%Y%m%d%H%M)"
    python3 -I scripts/make_update.py "$APP" --platform macos --marker --serial "$UPDATE_SERIAL" ||
        { echo "!! the update marker could not be written"; exit 1; }
fi
# Deepest first: loose libraries, then frameworks, then the setup's app, then the game's.
while IFS= read -r -d '' f; do sign "$f"; done < <(find "$APP" -name '*.dylib' -type f -print0)
while IFS= read -r -d '' f; do sign "$f"; done < <(find "$APP" -name '*.framework' -type d -prune -print0)
sign "$APP/Contents/Helpers/$SETUP.app"
sign "$APP"
while IFS= read -r -d '' f; do sign "$f"; done < <(find "$DLCM_APP" -name '*.dylib' -type f -print0)
while IFS= read -r -d '' f; do sign "$f"; done < <(find "$DLCM_APP" -name '*.framework' -type d -prune -print0)
sign "$DLCM_APP"
codesign --verify --deep --strict "$DLCM_APP" || { echo "!! the signed DLC Manager does not verify"; exit 1; }
echo "== DLCM_ARCHS=$(lipo -archs "$DLCM_APP/Contents/MacOS/swos-dlc-manager" 2>&1)"
codesign --verify --deep --strict "$APP" || { echo "!! the signed app does not verify"; exit 1; }
# The setup beside SWOS.app too (in the DMG and the zip), where a player sees it: the signed copy
# from Helpers, which finds the game's data in the SWOS.app next to it (tools/swosdata/app/main.cpp,
# GameAppDir "beside SWOS.app"). The game still runs the one inside itself.
ditto "$APP/Contents/Helpers/$SETUP.app" "$DMGROOT/$SETUP.app" &&
    codesign --verify --deep --strict "$DMGROOT/$SETUP.app" ||
    { echo "!! the setup beside the app does not verify"; exit 1; }
echo "== SIGNED_AS=$ID"

# The DMG: the app, the setup, the DLC Manager and a link to /Applications, to drag the app onto.
DMG="${PNAME// /-}-macOS.dmg"
ln -s /Applications "$DMGROOT/Applications"
rm -f "dist/$DMG"
hdiutil create -quiet -volname "$PNAME" -srcfolder "$DMGROOT" -ov -format UDZO "dist/$DMG" ||
    { echo "!! hdiutil failed"; exit 1; }
[ "$ID" = "-" ] || sign "dist/$DMG"
rm "$DMGROOT/Applications"

if [ "$NOTARY" = 1 ]; then
    echo "== notarizing dist/$DMG (a few minutes)"
    OUT="$(xcrun notarytool submit "dist/$DMG" --keychain-profile openswos-notary --keychain "$KC" --wait 2>&1)"
    echo "$OUT" | sed 's/^/   /'
    if ! echo "$OUT" | grep -q "status: Accepted"; then
        SUB="$(echo "$OUT" | sed -n 's/^ *id: //p' | head -1)"
        [ -n "$SUB" ] && xcrun notarytool log "$SUB" --keychain-profile openswos-notary --keychain "$KC"
        echo "!! notarization was not accepted"; exit 1
    fi
    # The ticket covers every signature the DMG holds: the DMG, the app and the setup inside it.
    xcrun stapler staple "dist/$DMG" >/dev/null && xcrun stapler staple "$APP" >/dev/null &&
        xcrun stapler staple "$APP/Contents/Helpers/$SETUP.app" >/dev/null &&
        xcrun stapler staple "$DMGROOT/$SETUP.app" >/dev/null &&
        xcrun stapler staple "$DLCM_APP" >/dev/null ||
        { echo "!! stapling failed"; exit 1; }
    spctl -a -t open --context context:primary-signature -v "dist/$DMG" 2>&1 | sed 's/^/   /'
    spctl -a -t exec -v "$APP" 2>&1 | sed 's/^/   /'
    spctl -a -t exec -v "$DLCM_APP" 2>&1 | sed 's/^/   /'
    echo "== NOTARIZED=yes"
    # The finished app (stapled: its ticket is in Contents/CodeResources) as the update's list.
    rm -rf dist/update-macos
    python3 -I scripts/make_update.py "$APP" --platform macos --serial "$UPDATE_SERIAL" --out dist/update-macos --no-pack ||
        { echo "!! the update's list could not be made"; exit 1; }
    echo "== UPDATE_SERIAL=$UPDATE_SERIAL"
else
    echo "== NOTARIZED=no"
fi

echo "== packing dist/$ZIP (the same app; ditto — preserves the frameworks' symlinks)"
rm -f "dist/$ZIP"
# (SWOS United: the folder -- SWOS.app and the DLC Manager beside it -- as the DMG has them)
ditto -c -k --sequesterRsrc --keepParent "$DMGROOT" "dist/$ZIP" || { echo "!! ditto failed"; exit 1; }
# zipinfo shows a leading 'l' in the mode column for a stored symlink. A plain
# `zip -r` would have followed them and this count would be 0.
echo "== SYMLINKS_IN_ZIP=$(zipinfo "dist/$ZIP" 2>/dev/null | grep -c '^l' || true)"
# Binaries-only archive, the macOS counterpart of SWOS.zip: just the universal
# binary, for someone who already has a bin/ tree. NOTE this one needs SDL2
# installed system-wide — the bundled SDL2.framework only ships inside the .app.
echo "== packing dist/$ZIPBIN (universal binary only)"
rm -f "dist/$ZIPBIN"
[ -f bin/SWOS.macos ] || { echo "!! bin/SWOS.macos missing"; exit 1; }
( cd bin && ditto -c -k --sequesterRsrc SWOS.macos "../dist/$ZIPBIN" ) \
    || { echo "!! ditto (binary) failed"; exit 1; }

# The Mac's part of <project>-Setup.zip (scripts/build_setup_zip.sh): a macOS/
# folder with the setup window and its command line. ditto, for the Slint dylib.
SETUP_PART="${PNAME// /-}-Setup-macOS.zip"
echo "== packing dist/$SETUP_PART (the setup, for ${PNAME// /-}-Setup.zip)"
rm -f "dist/$SETUP_PART"
# The setup's app is the one signed (and stapled) inside the game's; the command line is signed
# here and, signed, notarized with the folder (a bare program cannot be stapled: Gatekeeper asks
# Apple online the first time it runs).
STAGE="$WORK/macOS"
mkdir -p "$STAGE" &&
    ditto "$APP/Contents/Helpers/$SETUP.app" "$STAGE/$SETUP.app" &&
    cp tools/swosdata/build/swosdata-universal "$STAGE/swosdata" &&
    sign "$STAGE/swosdata" &&
    ditto -c -k --keepParent "$STAGE" "dist/$SETUP_PART" ||
    { echo "!! ditto (setup) failed"; exit 1; }
if [ "$NOTARY" = 1 ]; then
    echo "== notarizing dist/$SETUP_PART (swosdata)"
    # (the output taken whole first: `| grep -q` under pipefail failed an Accepted submission --
    # grep left at its first match and notarytool died of the broken pipe)
    OUT="$(xcrun notarytool submit "dist/$SETUP_PART" --keychain-profile openswos-notary --keychain "$KC" --wait 2>&1)"
    echo "$OUT" | grep "status:" | tail -1 | sed 's/^/   /'
    case "$OUT" in
        *"status: Accepted"*) ;;
        *) echo "!! notarization of the setup was not accepted"; exit 1 ;;
    esac
fi
rm -rf "$WORK"

echo "== DMG_NAME=$DMG"
echo "== BUILT_COMMIT=$(git rev-parse --short HEAD)"
echo "== ZIP_BYTES=$(stat -f%z "dist/$ZIP")"
echo "== ZIPBIN_BYTES=$(stat -f%z "dist/$ZIPBIN")"
echo "== REMOTE_OK"
REMOTE

grep -q "== REMOTE_OK" "$LOG" || { echo ""; echo "-- FAIL: remote build did not complete"; exit 1; }

DMG_NAME="$(sed -n 's/.*DMG_NAME=//p' "$LOG" | head -1)"
LPFILE="$(sed -n 's/^#define PROJECT_NAME  *"\([^"]*\)".*/\1/p' include/project_identity.h | head -1)"
LPFILE="${LPFILE// /-}"
if [ "$LOCAL" = 1 ]; then
    echo "-- built in place: the archives are already in dist/"
else
banner "fetch -> dist/$MAC_ZIP, dist/$MAC_ZIP_BIN"
mkdir -p dist
scp -q "$MAC_HOST:$MAC_PATH/dist/$DMG_NAME" "dist/$DMG_NAME" || { echo "-- FAIL: scp (.dmg)"; exit 1; }
scp -q "$MAC_HOST:$MAC_PATH/dist/$MAC_ZIP"     "dist/$MAC_ZIP"     || { echo "-- FAIL: scp (.app)"; exit 1; }
scp -q "$MAC_HOST:$MAC_PATH/dist/$MAC_ZIP_BIN" "dist/$MAC_ZIP_BIN" || { echo "-- FAIL: scp (binary)"; exit 1; }
# (named after the project, as the remote side named it: SWOS-United-Setup-macOS.zip)
scp -q "$MAC_HOST:$MAC_PATH/dist/$LPFILE-Setup-macOS.zip" "dist/$LPFILE-Setup-macOS.zip" ||
    { echo "-- FAIL: scp (setup)"; exit 1; }
fi
sed -n 's/.*BUILT_COMMIT=//p' "$LOG" | head -1 > "dist/$LPFILE-Setup-macOS.commit"

# The Mac's update into dist/update beside the other platforms' lists: its new files (named by their
# content: one already there is the same file), macos.json, the notes of windows.json when there is one
# (the release's), and update.zip made again -- every .gz packed here, every list's "gz" from them.
UPDATE_SERIAL="$(sed -n 's/.*UPDATE_SERIAL=//p' "$LOG" | head -1)"
if [ -n "$UPDATE_SERIAL" ]; then
    banner "update: macos.json, serial $UPDATE_SERIAL -> dist/update"
    mkdir -p dist/update/files
    if [ "$LOCAL" = 1 ]; then
        rsync -a --ignore-existing dist/update-macos/files/ dist/update/files/ && cp dist/update-macos/macos.json dist/update/
    else
        rsync -a --ignore-existing "$MAC_HOST:$MAC_PATH/dist/update-macos/files/" dist/update/files/ &&
            scp -q "$MAC_HOST:$MAC_PATH/dist/update-macos/macos.json" dist/update/macos.json
    fi || { echo "-- FAIL: bringing the Mac's update into dist/update"; exit 1; }
    if [ -f dist/update/windows.json ]; then
        python3 -I - dist/update/windows.json dist/update/macos.json <<'PY' || { echo "-- FAIL: macos.json's notes"; exit 1; }
import json, sys
notes = json.load(open(sys.argv[1], encoding="utf-8")).get("notes", "")
m = json.load(open(sys.argv[2], encoding="utf-8"))
m["notes"] = notes
open(sys.argv[2], "w", encoding="utf-8", newline="\n").write(json.dumps(m, indent=1) + "\n")
PY
    fi
    python3 -I scripts/make_update.py dist/update --zip-only || { echo "-- FAIL: dist/update/update.zip"; exit 1; }
else
    echo "-- update: none for the Mac (not notarized: an ad-hoc app does not update itself)"
fi

banner "SUMMARY"
printf '  built from commit  : %s\n' "$(sed -n 's/.*BUILT_COMMIT=//p' "$LOG" | head -1)"
printf '  injuries + cards   : %s\n' \
    "$( [ "$NOINJ" = 1 ] && echo 'on; testers can switch them off OFFLINE in SWOS.ini (tester build — SWOS_TEST_RULES=1)' || echo 'on  (release build: the setting is compiled out)' )"
printf '  save-format verify : off\n'
printf '  flag in build      : %s compile lines with -DSWOS_TEST_RULES=1\n' \
    "$(grep -c -- '-DSWOS_TEST_RULES=1' "$LOG")"
printf '  slices             : %s\n' "$(grep -m1 '^== lipo:' "$LOG" | sed 's/^== lipo: //')"
printf '  setup slices       : %s\n' "$(grep -m1 '^== setup lipo:' "$LOG" | sed 's/^== setup lipo: //')"
printf '  DLC Manager        : %s\n' "$(sed -n 's/.*DLCM_ARCHS=//p' "$LOG" | head -1)"
printf '  symlinks preserved : %s (0 would mean SDL2.framework is broken)\n' \
    "$(sed -n 's/.*SYMLINKS_IN_ZIP=//p' "$LOG" | head -1)"
printf '  signed as          : %s\n' "$(sed -n 's/.*SIGNED_AS=//p' "$LOG" | head -1)"
printf '  notarized          : %s\n' "$(sed -n 's/.*NOTARIZED=//p' "$LOG" | head -1)"
printf '  in-game update     : %s\n' "$( [ -n "$UPDATE_SERIAL" ] && echo "serial $UPDATE_SERIAL, dist/update/macos.json" || echo none)"
echo ""
ls -l "dist/$DMG_NAME" "dist/$MAC_ZIP" "dist/$MAC_ZIP_BIN" "dist/$LPFILE-Setup-macOS.zip"
