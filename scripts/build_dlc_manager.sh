#!/usr/bin/env bash
#
# build_dlc_manager.sh -- build the SWOS United DLC Manager (tools/dlc-manager, a submodule:
#                         github.com/SWOS-United/DLC-Manager) and stage it into a drop.
#
#   scripts/build_dlc_manager.sh linux            # -> tools/dlc-manager/build-dist-linux-x86_64/bin/swos-dlc-manager
#   scripts/build_dlc_manager.sh windows          # -> tools/dlc-manager/build_win_static/bin/Release/swos-dlc-manager.exe
#   scripts/build_dlc_manager.sh macos            # -> tools/dlc-manager/build-dist-macos/bin/swos-dlc-manager.app (on the Mac: arm64 or Intel)
#   scripts/build_dlc_manager.sh amiga            # -> tools/dlc-manager/amiga/dlc_manager/out/SWOS-DLC (+ .info)
#   scripts/build_dlc_manager.sh stage-portable DEST   # what SWOS-portable.zip carries, into DEST
#   scripts/build_dlc_manager.sh stage-windows DEST    # what the Windows installer carries, into DEST
#   scripts/build_dlc_manager.sh stage-macos DEST      # "SWOS United DLC Manager.app", into DEST (on the Mac)
#   scripts/build_dlc_manager.sh stage-amiga DRAWER    # SWOS-DLC + its icon, into the SWOS drawer
#   scripts/build_dlc_manager.sh check-windows         # the .exe's DLLs: every one shipped or Windows' own
#
# Exit status: 0 done, 1 failed, 3 a toolchain is missing (a SKIP for build_dist.sh, like `setup`).
# A stage-* with nothing built stages nothing, says so and exits 0: the drop goes out without it.
#
# The manager browses SWOS 2020's DLC catalogue, downloads packs and installs them as mods into
# the player's folder (mods/, enabled in that folder's SWOS.ini [mods]); the game needs nothing
# more. Its builds follow the data setup's (tools/swosdata):
#
#   Linux    CMake + Ninja here, against the system's SDL2/curl/libarchive and Slint's prebuilt C++
#            SDK (fetched once into build-slint-linux-x86_64 -- not the submodule's own
#            third_party/slint, which its fetch_slint.ps1 would fill with the WINDOWS SDK from the
#            same checkout). Built WITHOUT SDL2_mixer (CMAKE_DISABLE_FIND_PACKAGE_PkgConfig: the
#            mixer is found only through pkg-config): the audio preview is optional, and
#            libSDL2_mixer drags in fluidsynth & co., which a machine without it has none of.
#            Shipped beside the game as swos-dlc-manager.x86_64 with DT_RPATH (not RUNPATH: the
#            game's reason, .claude/CLAUDE.md) $ORIGIN/lib/x86_64, so it shares the game's
#            libSDL2 + libdecor there and adds libslint_cpp.so. libcurl, libarchive and
#            libinput (libslint_cpp's) are NOT bundled: on any desktop already (libcurl4 and
#            libarchive13 have many dependants; libinput is the X/Wayland input stack).
#   Windows  scripts/build_dlc_manager.bat through cmd.exe: MSVC + vcpkg (x64-windows-static) + the
#            static Slint the setup uses -- ONE .exe, no DLLs, no VC++ redistributable, like
#            the data setup's window (tools/swosdata/build.bat static). No vcpkg (VCPKG_ROOT) or no static Slint is a SKIP.
#   macOS    `macos` and `stage-macos`, run on the Mac by scripts/build_macos.sh: a .app for the Mac's own arch
#            beside SWOS.app in SWOS-macOS-app.zip (see build_macos below).
#   Amiga    amiga/dlc_manager's Makefile with the game's m68k toolchain and the Roadshow SDK's
#            netinclude (ROADSHOW_SDK). It goes INSIDE the SWOS drawer beside SWOS2 (it reads and
#            writes PROGDIR:mods/ and PROGDIR:data/MODS -- the game's). NOT in the setup's WHDLoad
#            package: WHDLoad takes the OS away, and the manager is an Intuition/bsdsocket program
#            run from Workbench -- and in that package the game's files are under data/, not
#            beside the program, so its PROGDIR: paths would miss them.
#
# Overrides: SLINT_VERSION (1.17.1), AMIGA_TOOLCHAIN, ROADSHOW_SDK, LINUX_LIBDIR, VCPKG_ROOT and
# SLINT_STATIC_ROOT (Windows side; read by the .bat).
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# The player's folder, as the game's (include/project_identity.h): where the manager installs
# mods and turns them on -- never a default of its own (DLC-Manager's SWOS_USER_DIR / _DOT_DIR).
USER_DIR=$(sed -n 's/^#define PROJECT_USER_DIR  *"\(.*\)"/\1/p' "$ROOT/include/project_identity.h")
USER_DOT_DIR=$(sed -n 's/^#define PROJECT_USER_DOT_DIR  *"\(.*\)"/\1/p' "$ROOT/include/project_identity.h")
# (its old name, moved over once -- empty in a fork without one)
USER_DIR_OLD=$(sed -n 's/^#define PROJECT_USER_DIR_OLD  *"\(.*\)"/\1/p' "$ROOT/include/project_identity.h")
[ -n "$USER_DIR" ] && [ -n "$USER_DOT_DIR" ] || { echo "build_dlc_manager: no PROJECT_USER_DIR in include/project_identity.h" >&2; exit 1; }
cd "$ROOT" || exit 1

DLCM="tools/dlc-manager"
SLINT_VERSION="${SLINT_VERSION:-1.17.1}"
SLINT_LINUX="$DLCM/build-slint-linux-x86_64"   # (build-*: ignored in the submodule)
LINUX_BUILD="${DLCM_LINUX_BUILD:-$DLCM/build-dist-linux-x86_64}"   # (build_dist.sh in its container: a dir of its own)
LINUX_BIN="$LINUX_BUILD/bin/swos-dlc-manager"
LINUX_NAME="swos-dlc-manager.x86_64"
# The game's lib/<arch> (build_dist.sh LINUX_SDL_LIBS): the manager shares them.
LINUX_LIBDIR="${LINUX_LIBDIR:-/usr/lib}"
LINUX_SHARED_LIBS="libSDL2-2.0.so.0 libdecor-0.so.0"
WIN_DIR="$DLCM/build_win_static/bin/Release"
WIN_EXE="$WIN_DIR/swos-dlc-manager.exe"
SLINT_MAC="$DLCM/build-slint-darwin-arm64"   # (build_macos: the Mac's own architecture)
MAC_BUILD="$DLCM/build-dist-macos"
AMIGA_TOOLCHAIN="${AMIGA_TOOLCHAIN:-/mnt/c/Users/headk/.vscode/extensions/bartmanabyss.amiga-debug-1.8.2/bin/linux}"
ROADSHOW_SDK="${ROADSHOW_SDK:-/mnt/c/Projects/Amiga/Roadshow/Roadshow-SDK-1.8}"
AMIGA_OUT="$DLCM/amiga/dlc_manager/out"

say() { echo "build_dlc_manager: $*"; }
skip() { say "SKIP: $*" >&2; exit 3; }
die() { say "$*" >&2; exit 1; }

[ -f "$DLCM/CMakeLists.txt" ] ||
    die "$DLCM is empty: git submodule update --init $DLCM"

# The DLC previews (.wav/.ogg/.mp3, DLC-Manager's apps/dlc_manager/main.cpp) need SDL2_mixer. A
# distro's links fluidsynth, modplug, mpg123, opus and FLAC (and they jack, glib, readline...), the
# stack CLAUDE.md says not to bundle; so our own, STATIC, with only SDL2_mixer's built-in decoders
# (WAV, stb_vorbis, minimp3, dr_flac): linked into the manager, nothing beside it to ship.
SDL2_MIXER_VERSION=2.8.1
build_sdl2_mixer_static() {   # $1 = the install prefix; the rest: cmake arguments (the Mac's SDL2, arch)
    local prefix="$1" src="$1-src"
    shift
    [ -f "$prefix/lib/cmake/SDL2_mixer/SDL2_mixerConfig.cmake" ] && return 0
    local url="https://github.com/libsdl-org/SDL_mixer/releases/download/release-$SDL2_MIXER_VERSION/SDL2_mixer-$SDL2_MIXER_VERSION.tar.gz"
    say "fetching $url"
    rm -rf "$src" && mkdir -p "$src" &&
        curl -fsSL "$url" | tar -xz -C "$src" --strip-components=1 || die "cannot fetch SDL2_mixer $SDL2_MIXER_VERSION"
    cmake -S "$src" -B "$src/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix" \
          -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DBUILD_SHARED_LIBS=OFF -DSDL2MIXER_SAMPLES=OFF \
          -DSDL2MIXER_VENDORED=OFF -DSDL2MIXER_DEPS_SHARED=OFF \
          -DSDL2MIXER_VORBIS=STB -DSDL2MIXER_MP3=ON -DSDL2MIXER_MP3_MINIMP3=ON -DSDL2MIXER_MP3_MPG123=OFF \
          -DSDL2MIXER_FLAC=ON -DSDL2MIXER_FLAC_DRFLAC=ON -DSDL2MIXER_FLAC_LIBFLAC=OFF \
          -DSDL2MIXER_OPUS=OFF -DSDL2MIXER_MOD=OFF -DSDL2MIXER_MIDI=OFF -DSDL2MIXER_WAVPACK=OFF \
          -DSDL2MIXER_GME=OFF "$@" >/dev/null &&
        cmake --build "$src/build" >/dev/null && cmake --install "$src/build" >/dev/null ||
        die "SDL2_mixer $SDL2_MIXER_VERSION did not build (static, built-in decoders)"
    rm -rf "$src"
}

build_linux() {
    [ "$(uname -s)" = Linux ] && [ "$(uname -m)" = x86_64 ] || skip "the Linux build is x86_64 Linux only"
    command -v cmake >/dev/null && command -v ninja >/dev/null || skip "no cmake/ninja"
    if [ ! -f "$SLINT_LINUX/lib/cmake/Slint/SlintConfig.cmake" ]; then
        # (scripts/fetch_slint.sh's download, into a folder of its own)
        local url="https://github.com/slint-ui/slint/releases/download/v$SLINT_VERSION/Slint-cpp-$SLINT_VERSION-Linux-x86_64.tar.gz"
        say "fetching $url"
        mkdir -p "$SLINT_LINUX" &&
            curl -fsSL "$url" | tar -xz -C "$SLINT_LINUX" --strip-components=1 ||
            { rm -rf "$SLINT_LINUX"; die "cannot fetch Slint $SLINT_VERSION"; }
    fi
    build_sdl2_mixer_static "$ROOT/$LINUX_BUILD-mixer"
    # '\$ORIGIN': the flag goes through Ninja to /bin/sh, which would expand a bare one to nothing.
    # BUILD_WITH_INSTALL_RPATH: the project's INSTALL_RPATH ($ORIGIN) in the built file, not the
    # build tree's path; the flag adds lib/x86_64 after it.
    cmake -S "$DLCM" -B "$LINUX_BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release \
          -DSWOS_SLINT_ROOT="$ROOT/$SLINT_LINUX" \
          -DSWOS_USER_DIR="$USER_DIR" -DSWOS_USER_DOT_DIR="$USER_DOT_DIR" -DSWOS_USER_DIR_OLD="$USER_DIR_OLD" \
          -DCMAKE_DISABLE_FIND_PACKAGE_PkgConfig=ON \
          -DSDL2_mixer_DIR="$ROOT/$LINUX_BUILD-mixer/lib/cmake/SDL2_mixer" \
          -DCMAKE_BUILD_WITH_INSTALL_RPATH=ON \
          '-DCMAKE_EXE_LINKER_FLAGS=-Wl,--disable-new-dtags -Wl,-rpath,\$ORIGIN/lib/x86_64' >/dev/null ||
        die "cmake configure failed (missing libsdl2-dev / libcurl4-openssl-dev / libarchive-dev?)"
    cmake --build "$LINUX_BUILD" || die "build failed"
    grep -aq 'Mix_LoadWAV_RW' "$LINUX_BIN" ||     # (SDL2_mixer's own message: linked in)
        die "$LINUX_BIN was built without SDL2_mixer: no DLC previews"
    readelf -d "$LINUX_BIN" | grep -q 'SDL2_mixer' && die "$LINUX_BIN needs a shared SDL2_mixer (it must be the static one)"
    readelf -d "$LINUX_BIN" | grep -q 'RPATH.*\$ORIGIN/lib/x86_64' ||
        die "$LINUX_BIN has no DT_RPATH \$ORIGIN/lib/x86_64"
    say "OK: $LINUX_BIN"
}

build_windows() {
    command -v cmd.exe >/dev/null 2>&1 || skip "no Windows side (cmd.exe)"
    local win; win="$(wslpath -w "$ROOT" 2>/dev/null)" || skip "cannot map $ROOT to a Windows path"
    ( cd /mnt/c && cmd.exe /c "cd /d $win && set SWOS_USER_DIR=$USER_DIR&& set SWOS_USER_DOT_DIR=$USER_DOT_DIR&& set SWOS_USER_DIR_OLD=$USER_DIR_OLD&& scripts\\build_dlc_manager.bat" )
    case $? in
        0) ;;
        3) exit 3 ;;   # (the .bat said which toolchain)
        *) die "scripts/build_dlc_manager.bat failed" ;;
    esac
    [ -f "$WIN_EXE" ] || die "$WIN_EXE was not produced"
    check_windows || exit 1
    say "OK: $WIN_EXE"
}

# Every DLL the .exe (and any DLL shipped beside it) imports must be shipped beside it or be
# Windows' own -- and never the VC++ runtime, which a player may not have (the static build links
# it in). Windows' own = in System32 here; objdump reads the PE import tables (no cygcheck: this is
# an MSVC binary, not a Cygwin one -- scripts/check_win_dlls.sh is the game's).
check_windows() {
    [ -f "$WIN_EXE" ] || { say "check-windows: no $WIN_EXE"; return 2; }
    local sys todo="$WIN_EXE" seen=" " bad="" f d
    local s32=/mnt/c/Windows/System32
    [ -d "$s32" ] || s32=/cygdrive/c/Windows/System32      # (run inside Cygwin)
    sys=" $(ls "$s32" 2>/dev/null | tr 'A-Z' 'a-z' | tr '\n' ' ') "
    while [ -n "$todo" ]; do
        set -- $todo; f="$1"; shift; todo="$*"
        for d in $(objdump -p "$f" 2>/dev/null | sed -n 's/^\s*DLL Name: //p'); do
            case "$seen" in *" ${d,,} "*) continue ;; esac
            seen="$seen${d,,} "
            case "${d,,}" in
                vcruntime*|msvcp*|concrt*) bad="$bad $d(VC++ runtime)" ;;
                api-ms-win-*|ext-ms-*) ;;
                *) if [ -f "$WIN_DIR/$d" ]; then todo="$todo $WIN_DIR/$d"
                   elif [[ "$sys" != *" ${d,,} "* ]]; then bad="$bad $d"; fi ;;
            esac
        done
    done
    [ -z "$bad" ] || { say "check-windows: $WIN_EXE needs DLLs a player may not have:$bad" >&2; return 1; }
    say "check-windows: all $(echo $seen | wc -w) DLLs are shipped or Windows' own"
}

# macOS: run ON the Mac by scripts/build_macos.sh, for the Mac's own architecture (arm64 or x86_64).
# SDL2 is the game's: the official SDL2.framework in /Library/Frameworks or ~/Library/Frameworks (a
# real SDL2, not Homebrew's sdl2-compat, which dlopens SDL3), bundled into the .app beside
# libslint_cpp.dylib (the project's CMake puts that one there); every other non-system dylib
# (libarchive and its xz/zstd/lz4/b2 from Homebrew, or our own libarchive, below) is copied into
# Contents/Frameworks and pointed at through @rpath, then the bundle is signed ad hoc again
# (install_name_tool breaks an arm64 signature). curl is the SDK's. No SDL2_mixer, as on Linux.
# A Mac WITHOUT Homebrew (or an Intel one) needs no admin password: macos_deps builds libarchive
# (with a static xz inside) into $MAC_DEPS, ninja comes from pip --user, and on Intel -- Slint
# publishes no Darwin-x86_64 SDK -- Slint itself is built from its release tag (Rust; ~20 min once).
MAC_ARCH="$(uname -m 2>/dev/null)"
MAC_DEPS="$ROOT/$DLCM/build-deps-darwin-$MAC_ARCH"
XZ_VERSION=5.8.1
LIBARCHIVE_VERSION=3.8.1
macos_deps() {
    local src="$MAC_DEPS/src" jobs; jobs="$(sysctl -n hw.ncpu)"
    mkdir -p "$src" || die "cannot make $src"
    if [ ! -f "$MAC_DEPS/lib/liblzma.a" ]; then
        say "building xz $XZ_VERSION (static) into $MAC_DEPS"
        [ -d "$src/xz-$XZ_VERSION" ] || curl -fsSL "https://github.com/tukaani-project/xz/releases/download/v$XZ_VERSION/xz-$XZ_VERSION.tar.gz" |
            tar -xz -C "$src" || die "cannot fetch xz $XZ_VERSION"
        cmake -S "$src/xz-$XZ_VERSION" -B "$src/xz-build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
              -DBUILD_SHARED_LIBS=OFF -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DXZ_TOOL_XZ=OFF \
              -DXZ_TOOL_XZDEC=OFF -DXZ_TOOL_LZMADEC=OFF -DXZ_TOOL_LZMAINFO=OFF -DXZ_TOOL_SCRIPTS=OFF -DXZ_DOC=OFF \
              -DXZ_NLS=OFF -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 -DCMAKE_INSTALL_PREFIX="$MAC_DEPS" >/dev/null &&
            cmake --build "$src/xz-build" && cmake --install "$src/xz-build" >/dev/null || die "xz build failed"
    fi
    if [ ! -f "$MAC_DEPS/lib/libarchive.dylib" ]; then
        say "building libarchive $LIBARCHIVE_VERSION into $MAC_DEPS"
        [ -d "$src/libarchive-$LIBARCHIVE_VERSION" ] || curl -fsSL "https://github.com/libarchive/libarchive/releases/download/v$LIBARCHIVE_VERSION/libarchive-$LIBARCHIVE_VERSION.tar.gz" |
            tar -xz -C "$src" || die "cannot fetch libarchive $LIBARCHIVE_VERSION"
        cmake -S "$src/libarchive-$LIBARCHIVE_VERSION" -B "$src/libarchive-build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
              -DCMAKE_PREFIX_PATH="$MAC_DEPS" -DCMAKE_INSTALL_PREFIX="$MAC_DEPS" -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 \
              -DCMAKE_INSTALL_LIBDIR=lib -DCMAKE_INSTALL_INCLUDEDIR=include -DCMAKE_INSTALL_BINDIR=bin \
              -DENABLE_OPENSSL=OFF -DENABLE_MBEDTLS=OFF -DENABLE_NETTLE=OFF -DENABLE_LZ4=OFF -DENABLE_ZSTD=OFF \
              -DENABLE_LZO=OFF -DENABLE_LIBB2=OFF -DENABLE_LIBXML2=OFF -DENABLE_EXPAT=OFF -DENABLE_PCREPOSIX=OFF \
              -DENABLE_PCRE2POSIX=OFF -DENABLE_ACL=OFF -DENABLE_XATTR=OFF -DENABLE_TAR=OFF -DENABLE_CPIO=OFF \
              -DENABLE_CAT=OFF -DENABLE_UNZIP=OFF -DENABLE_TEST=OFF -DENABLE_INSTALL=ON >/dev/null &&
            cmake --build "$src/libarchive-build" && cmake --install "$src/libarchive-build" >/dev/null ||
            die "libarchive build failed"
        rm -f "$MAC_DEPS/lib/libarchive.a"
    fi
}
macos_slint_from_source() {   # (Intel: Slint publishes no Darwin-x86_64 SDK)
    export PATH="$HOME/.cargo/bin:$PATH"
    command -v cargo >/dev/null || skip "no Rust to build Slint for macOS $MAC_ARCH (https://rustup.rs)"
    local src="$DLCM/build-slint-src-$SLINT_VERSION"
    say "building Slint $SLINT_VERSION from source for $MAC_ARCH (once; ~20 minutes)"
    [ -d "$src" ] || git clone -q --depth 1 --branch "v$SLINT_VERSION" https://github.com/slint-ui/slint.git "$src" ||
        die "cannot fetch Slint $SLINT_VERSION's source"
    cmake -S "$src" -B "$src/build-$MAC_ARCH" -G Ninja -DCMAKE_BUILD_TYPE=Release \
          -DCMAKE_OSX_ARCHITECTURES="$MAC_ARCH" -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 \
          -DSLINT_FEATURE_RENDERER_SOFTWARE=ON -DSLINT_FEATURE_RENDERER_SKIA=OFF \
          -DSLINT_FEATURE_INTERPRETER=OFF -DSLINT_FEATURE_TESTING=OFF \
          -DSLINT_BUILD_EXAMPLES=OFF -DSLINT_BUILD_TESTING=OFF -DCMAKE_INSTALL_PREFIX="$ROOT/$SLINT_MAC" >/dev/null &&
        cmake --build "$src/build-$MAC_ARCH" && cmake --install "$src/build-$MAC_ARCH" >/dev/null ||
        { rm -rf "$SLINT_MAC"; die "Slint build failed"; }
}
build_macos() {
    [ "$(uname -s)" = Darwin ] || skip "the macOS build runs on a Mac (scripts/build_macos.sh)"
    case "$MAC_ARCH" in arm64|x86_64) ;; *) skip "macOS $MAC_ARCH" ;; esac
    SLINT_MAC="$DLCM/build-slint-darwin-$MAC_ARCH"
    export PATH="/opt/homebrew/bin:/usr/local/bin:$PATH"
    command -v cmake >/dev/null || skip "no cmake (brew install cmake, or https://cmake.org)"
    if ! command -v ninja >/dev/null; then
        PATH="$(python3 -m site --user-base 2>/dev/null)/bin:$PATH"
        command -v ninja >/dev/null || { say "installing ninja (pip --user)"; python3 -m pip install -q --user ninja; } ||
            skip "no ninja (brew install ninja, or python3 -m pip install --user ninja)"
    fi
    local fw=/Library/Frameworks/SDL2.framework
    [ -f "$fw/Resources/CMake/sdl2-config.cmake" ] || fw="$HOME/Library/Frameworks/SDL2.framework"
    [ -f "$fw/Resources/CMake/sdl2-config.cmake" ] ||
        skip "no SDL2.framework (with its CMake files) in /Library/Frameworks or ~/Library/Frameworks: the game's SDL2"
    local prefix=""
    if command -v brew >/dev/null && brew --prefix libarchive >/dev/null 2>&1; then
        :   # (the project's CMake finds Homebrew's)
    else
        macos_deps; prefix="$MAC_DEPS"
    fi
    if [ ! -f "$SLINT_MAC/lib/cmake/Slint/SlintConfig.cmake" ] && [ "$MAC_ARCH" = x86_64 ]; then
        macos_slint_from_source
    elif [ ! -f "$SLINT_MAC/lib/cmake/Slint/SlintConfig.cmake" ]; then
        local url="https://github.com/slint-ui/slint/releases/download/v$SLINT_VERSION/Slint-cpp-$SLINT_VERSION-Darwin-arm64.tar.gz"
        say "fetching $url"
        mkdir -p "$SLINT_MAC" &&
            curl -fsSL "$url" | tar -xz -C "$SLINT_MAC" --strip-components=1 ||
            { rm -rf "$SLINT_MAC"; die "cannot fetch Slint $SLINT_VERSION"; }
    fi
    build_sdl2_mixer_static "$ROOT/$MAC_BUILD-mixer" -DSDL2_DIR="$fw/Resources/CMake" \
        -DCMAKE_OSX_ARCHITECTURES="$MAC_ARCH" -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0
    cmake -S "$DLCM" -B "$MAC_BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release \
          -DSWOS_SLINT_ROOT="$ROOT/$SLINT_MAC" -DSDL2_DIR="$fw/Resources/CMake" \
          ${prefix:+-DCMAKE_PREFIX_PATH="$prefix"} \
          -DCMAKE_OSX_ARCHITECTURES="$MAC_ARCH" -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 \
          -DSWOS_USER_DIR="$USER_DIR" -DSWOS_USER_DOT_DIR="$USER_DOT_DIR" -DSWOS_USER_DIR_OLD="$USER_DIR_OLD" \
          -DCMAKE_DISABLE_FIND_PACKAGE_PkgConfig=ON \
          -DSDL2_mixer_DIR="$ROOT/$MAC_BUILD-mixer/lib/cmake/SDL2_mixer" >/dev/null ||
        die "cmake configure failed (brew install libarchive?)"
    cmake --build "$MAC_BUILD" || die "build failed"
    local app="$MAC_BUILD/bin/swos-dlc-manager.app" fws
    [ -d "$app" ] || die "no $app"
    fws="$app/Contents/Frameworks"
    mkdir -p "$fws" && rm -rf "$fws/SDL2.framework" && ditto "$fw" "$fws/SDL2.framework" || die "cannot bundle SDL2.framework"
    # Homebrew's dylibs, recursively: copy, re-id, repoint every reference.
    local todo="$app/Contents/MacOS/swos-dlc-manager" f d n
    while [ -n "$todo" ]; do
        set -- $todo; f="$1"; shift; todo="$*"
        for d in $(otool -L "$f" | awk 'NR > 1 { print $1 }' | grep -E "^(/opt/homebrew|/usr/local|$MAC_DEPS)/"); do
            n="$(basename "$d")"
            if [ ! -f "$fws/$n" ]; then
                cp -L "$d" "$fws/$n" && chmod u+w "$fws/$n" &&
                    install_name_tool -id "@rpath/$n" "$fws/$n" 2>/dev/null || die "cannot bundle $d"
                todo="$todo $fws/$n"
            fi
            install_name_tool -change "$d" "@rpath/$n" "$f" 2>/dev/null || die "cannot repoint $d in $f"
        done
    done
    # Our own libarchive (macos_deps) is named @rpath/...: copy it in too.
    local exe="$app/Contents/MacOS/swos-dlc-manager" r
    for d in $(otool -L "$exe" | awk 'NR > 1 { print $1 }' | grep '^@rpath/lib'); do
        n="${d#@rpath/}"
        [ -f "$fws/$n" ] || [ ! -f "$MAC_DEPS/lib/$n" ] || { cp -L "$MAC_DEPS/lib/$n" "$fws/$n" && chmod u+w "$fws/$n"; } ||
            die "cannot bundle $n"
    done
    # The build Mac's own folders (Slint's lib, the SDL2.framework's parent, $MAC_DEPS) leave the rpath:
    # on another Mac they are not there, and here they would hide a library missing from the bundle.
    for r in $(otool -l "$exe" | awk '$1 == "path" { print $2 }' | grep '^/'); do
        install_name_tool -delete_rpath "$r" "$exe" 2>/dev/null || die "cannot drop the rpath $r"
    done
    for d in $(otool -L "$exe" | awk 'NR > 1 { print $1 }' | grep '^@rpath/'); do
        [ -e "$fws/${d#@rpath/}" ] || die "$app needs $d, which is not in Contents/Frameworks"
    done
    # (a dylib in Frameworks finds its siblings through the executable's rpath, ../Frameworks)
    codesign --force --deep -s - "$app" >/dev/null 2>&1 || die "codesign failed"
    if find "$app" -type f \( -perm -u+x -o -name '*.dylib' \) -exec otool -L {} \; 2>/dev/null |
           grep -E "^\s+(/opt/homebrew|/usr/local|$MAC_DEPS)/"; then
        die "$app still needs Homebrew or $MAC_DEPS (above)"
    fi
    say "OK: $app ($(lipo -archs "$app/Contents/MacOS/swos-dlc-manager"))"
}

stage_macos() {   # DEST (the app zip's folder, beside SWOS.app)
    local app="$MAC_BUILD/bin/swos-dlc-manager.app"
    [ -d "$app" ] || { say "NOTE: no macOS manager built ($app)"; return 0; }
    ditto "$app" "$1/SWOS United DLC Manager.app" || die "cannot stage $app"
    say "staged SWOS United DLC Manager.app"
}

build_amiga() {
    local gcc="$AMIGA_TOOLCHAIN/opt/bin/m68k-amiga-elf-gcc"
    [ -x "$gcc" ] || command -v m68k-amiga-elf-gcc >/dev/null 2>&1 ||
        skip "no m68k-amiga-elf-gcc (set AMIGA_TOOLCHAIN)"
    [ -d "$ROADSHOW_SDK/netinclude" ] ||
        skip "no Roadshow SDK at $ROADSHOW_SDK (set ROADSHOW_SDK; the manager's network code needs its netinclude)"
    PATH="$AMIGA_TOOLCHAIN/opt/bin:$AMIGA_TOOLCHAIN:$PATH" \
        make -C "$DLCM/amiga/dlc_manager" ROADSHOW_SDK="$ROADSHOW_SDK" >/dev/null || die "Amiga build failed"
    [ -f "$AMIGA_OUT/SWOS-DLC" ] && [ -f "$AMIGA_OUT/SWOS-DLC.info" ] || die "no $AMIGA_OUT/SWOS-DLC (+ .info)"
    say "OK: $AMIGA_OUT/SWOS-DLC ($(stat -c %s "$AMIGA_OUT/SWOS-DLC") bytes)"
}

stage_linux() {   # DEST
    [ -f "$LINUX_BIN" ] || { say "NOTE: no Linux manager built ($LINUX_BIN)"; return 0; }
    mkdir -p "$1/lib/x86_64" &&
        cp "$LINUX_BIN" "$1/$LINUX_NAME" &&
        cp -L "$SLINT_LINUX/lib/libslint_cpp.so" "$1/lib/x86_64/" &&
        strip --strip-unneeded "$1/lib/x86_64/libslint_cpp.so" || die "cannot stage the Linux manager"
    local l
    for l in $LINUX_SHARED_LIBS; do
        [ -f "$1/lib/x86_64/$l" ] && continue
        cp -L "$LINUX_LIBDIR/x86_64-linux-gnu/$l" "$1/lib/x86_64/$l" ||
            say "NOTE: $l not found: the manager needs a system one" >&2
    done
    say "staged $LINUX_NAME + lib/x86_64/libslint_cpp.so"
}

stage_windows() {   # DEST
    [ -f "$WIN_EXE" ] || { say "NOTE: no Windows manager built ($WIN_EXE)"; return 0; }
    check_windows || die "not staging $WIN_EXE"
    mkdir -p "$1" && cp "$WIN_EXE" "$1/" || die "cannot stage $WIN_EXE"
    # (a DLL beside it, if the build ever stops being static; check_windows has vetted them)
    local f
    for f in "$WIN_DIR"/*.dll; do [ -f "$f" ] && { cp "$f" "$1/" || die "cannot stage $f"; }; done
    say "staged $(basename "$WIN_EXE")"
}

stage_amiga() {   # DRAWER
    [ -f "$AMIGA_OUT/SWOS-DLC" ] || { say "NOTE: no Amiga manager built ($AMIGA_OUT/SWOS-DLC)"; return 0; }
    cp "$AMIGA_OUT/SWOS-DLC" "$AMIGA_OUT/SWOS-DLC.info" "$1/" || die "cannot stage SWOS-DLC"
    say "staged SWOS-DLC + SWOS-DLC.info"
}

case "${1:-}" in
    linux)          build_linux ;;
    windows)        build_windows ;;
    macos)          build_macos ;;
    amiga)          build_amiga ;;
    check-windows)  check_windows ;;
    stage-portable) [ -n "${2:-}" ] || die "stage-portable DEST"; stage_linux "$2"; stage_windows "$2" ;;
    stage-windows)  [ -n "${2:-}" ] || die "stage-windows DEST"; stage_windows "$2" ;;
    stage-macos)    [ -n "${2:-}" ] || die "stage-macos DEST"; stage_macos "$2" ;;
    stage-amiga)    [ -n "${2:-}" ] || die "stage-amiga DRAWER"; stage_amiga "$2" ;;
    *) awk 'NR >= 3 { if ($0 !~ /^#/) exit; sub(/^# ?/, ""); print }' "${BASH_SOURCE[0]}"; exit 2 ;;
esac
