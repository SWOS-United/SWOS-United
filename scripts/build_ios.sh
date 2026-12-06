#!/usr/bin/env bash
# build_ios.sh -- SWOS United for iOS (docs/MOBILE.md), built on a Mac with packaging/mobile/CMakeLists.txt:
# run on a Mac, in this checkout; elsewhere over ssh to MAC_HOST (as scripts/build_macos.sh).
#
#   scripts/build_ios.sh               -> dist/SWOS-United-iOS.ipa: for an iPhone or iPad, UNSIGNED for
#                                         sideloading (AltStore, Sideloadly: they sign it with the
#                                         player's own Apple ID)
#   scripts/build_ios.sh sim           the simulator's build, on the Mac only (a test: xcrun simctl)
#   scripts/build_ios.sh --release     a public build (the testers' rule compiled out)
#   scripts/build_ios.sh --no-pull     build the Mac's tree as it is
#
# The Mac needs Xcode and Homebrew's cmake and ninja. Its checkout (MAC_PATH) is pulled first and
# the commit it built is printed, as build_macos.sh does: a stale Mac is invisible otherwise.
# Overrides: MAC_HOST (unset on a Mac: build here; required elsewhere), MAC_PATH (~/SWOS-United over ssh).
set -uo pipefail
cd "$(dirname "$0")/.."

MAC_HOST="${MAC_HOST:-}"
LOCAL=0
if [ -z "$MAC_HOST" ]; then
    [ "$(uname -s)" = Darwin ] ||
        { echo "build_ios: not a Mac -- set MAC_HOST=<user@mac> (and MAC_PATH) to build on one over ssh" >&2; exit 2; }
    LOCAL=1
    MAC_PATH="$(pwd)"
fi
MAC_PATH="${MAC_PATH:-~/SWOS-United}"
WHAT=device
TEST_RULES=ON
DO_PULL=1
for a in "$@"; do
    case "$a" in
        sim) WHAT=sim ;;
        --release) TEST_RULES=OFF ;;
        --no-pull) DO_PULL=0 ;;
        -h|--help) sed -n '2,16p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "build_ios: unknown argument $a" >&2; exit 2 ;;
    esac
done

if [ "$WHAT" = sim ]; then SDK=iphonesimulator; DIR=build-ios-sim; else SDK=iphoneos; DIR=build-ios-device; fi

# (one remote script: ssh joins its arguments into one string, so the values go in quoted -- printf %q.
#  No backslash-newline continuations in it: this heredoc is unquoted, so a "\\" at a line's end
#  reaches the Mac as "\ " -- an escaped space, a stray " " argument -- and git took it for a path,
#  "pathspec ' ' did not match" (2026-11-09). Long commands go on one line.)
REMOTE=$(cat <<EOF
set -e
export PATH=/opt/homebrew/bin:/usr/local/bin:\$PATH
cd $MAC_PATH
if [ $DO_PULL = 1 ]; then
    git pull -q --ff-only
    git submodule update --init -q third_party/ggpo-x third_party/glslang third_party/SPIRV-Cross
fi
echo "built from commit  : \$(git rev-parse --short=8 HEAD)\$(git diff --quiet HEAD || echo ' (dirty)')"
rm -rf $DIR
CMAKE_ARGS="-DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=$SDK -DCMAKE_OSX_ARCHITECTURES=arm64"
CMAKE_ARGS="\$CMAKE_ARGS -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 -DSWOS_TEST_RULES=$TEST_RULES"
cmake -S packaging/mobile -B $DIR -G Ninja \$CMAKE_ARGS > $DIR.configure.log 2>&1 || { tail -20 $DIR.configure.log; exit 1; }
cmake --build $DIR -j8 > $DIR.build.log 2>&1 || { grep -E "error|^ld: " $DIR.build.log | grep -v warning | head -20; exit 1; }
if [ $WHAT = sim ]; then
    codesign --force --sign - $DIR/SWOSU.app
    echo "simulator app: \$PWD/$DIR/SWOSU.app"
else
    rm -rf $DIR/Payload $DIR/SWOS-United-iOS.ipa
    mkdir $DIR/Payload
    cp -R $DIR/SWOSU.app $DIR/Payload/
    (cd $DIR && /usr/bin/ditto -c -k --sequesterRsrc --keepParent Payload SWOS-United-iOS.ipa)
    echo "ipa: \$PWD/$DIR/SWOS-United-iOS.ipa (\$(du -h $DIR/SWOS-United-iOS.ipa | cut -f1))"
fi
EOF
)
echo "== iOS build on ${MAC_HOST:-this Mac} ($WHAT, test rules $TEST_RULES)"
if [ "$LOCAL" = 1 ]; then bash -c "$REMOTE"; else ssh "$MAC_HOST" "bash -c $(printf %q "$REMOTE")"; fi ||
    { echo "build_ios: FAILED" >&2; exit 1; }
if [ "$WHAT" = device ]; then
    mkdir -p dist
    # (the commit it is, for scripts/upload_itch.sh: -dirty never goes out)
    if [ "$LOCAL" = 1 ]; then
        cp "$DIR/SWOS-United-iOS.ipa" dist/SWOS-United-iOS.ipa || exit 1
        echo $(git rev-parse --short=8 HEAD)$(git diff --quiet HEAD || echo -dirty) > dist/SWOS-United-iOS.commit
    else
    scp -q "$MAC_HOST:$MAC_PATH/$DIR/SWOS-United-iOS.ipa" dist/SWOS-United-iOS.ipa || exit 1
    ssh "$MAC_HOST" "cd $MAC_PATH && echo \$(git rev-parse --short=8 HEAD)\$(git diff --quiet HEAD || echo -dirty)" \
        > dist/SWOS-United-iOS.commit
    fi
    echo "dist/SWOS-United-iOS.ipa ($(cat dist/SWOS-United-iOS.commit))"
fi
