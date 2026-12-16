#!/bin/sh
# SDL2 for each Linux architecture of a drop, into /usr/lib/<triplet> -- where the Makefile's
# pkg-config and build_dist.sh's lib/<arch> bundling look. (Run by the Containerfile.)
#
# Our own build, not Ubuntu 22.04's libsdl2 (2.0.20): the release 0.9C shipped (2.32.10, so the
# game controller mappings stay as new), and with every backend -- X11, Wayland, libdecor, KMSDRM,
# ALSA, PulseAudio, libudev -- loaded at run time: the library needs nothing but libc, and a
# machine without Wayland or PulseAudio just has that backend missing, where a distribution's
# SDL2 (backends linked) does not load at all.
set -eu
V=2.32.10
mkdir -p /tmp/sdl && cd /tmp/sdl
curl -fsSL "https://github.com/libsdl-org/SDL/releases/download/release-$V/SDL2-$V.tar.gz" | tar -xz
for spec in x86_64-linux-gnu:x86_64:gcc i386-linux-gnu:i686:i686-linux-gnu-gcc \
            aarch64-linux-gnu:aarch64:aarch64-linux-gnu-gcc arm-linux-gnueabihf:armv7l:arm-linux-gnueabihf-gcc; do
    t=${spec%%:*}; rest=${spec#*:}; cpu=${rest%%:*}; cc=${rest#*:}
    PKG_CONFIG_LIBDIR=/usr/lib/$t/pkgconfig:/usr/share/pkgconfig \
    cmake -S SDL2-$V -B b-$t -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr \
          -DCMAKE_INSTALL_LIBDIR=lib/$t -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=$cpu \
          -DCMAKE_C_COMPILER=$cc -DSDL_STATIC=OFF -DSDL_TEST=OFF \
          -DSDL_PIPEWIRE=OFF -DSDL_JACK=OFF -DSDL_SNDIO=OFF >/dev/null
    cmake --build b-$t >/dev/null
    cmake --install b-$t >/dev/null
    # (dlopen'd backends: the only DT_NEEDED left are libc's own)
    if readelf -d /usr/lib/$t/libSDL2-2.0.so.0 | grep NEEDED | grep -vqE 'lib(c|m)\.so|ld-linux'; then
        echo "build_sdl2: $t's libSDL2 links more than libc:" >&2
        readelf -d /usr/lib/$t/libSDL2-2.0.so.0 | grep NEEDED >&2
        exit 1
    fi
    echo "SDL2 $V: $t"
done
