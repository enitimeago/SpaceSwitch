#!/bin/sh
# Builds libSDL3.so.0 of SDL 3.4.22 for the AppImage, with SDL's default SDL_DEPS_SHARED: it opens X11, Wayland,
# libdecor, ALSA, PulseAudio and the others at run time and needs only glibc. The SDL3 of the Linux build image links
# them, and does not load on a PC that lacks one of them.
set -eu

if [ "$#" -ne 2 ]; then
    echo "usage: build-sdl3.sh <install prefix> <work folder>" >&2
    exit 2
fi
prefix=$1
work=$2

version=3.4.22
url=https://github.com/libsdl-org/SDL/releases/download/release-$version/SDL3-$version.tar.gz
sha=60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427

mkdir -p "$work"
archive="$work/SDL3-$version.tar.gz"
if [ ! -f "$archive" ] || [ "$(sha256sum "$archive" | cut -d' ' -f1)" != "$sha" ]; then
    curl -fsSL --retry 5 --retry-all-errors --connect-timeout 20 --speed-limit 1024 --speed-time 30 \
        -o "$archive.part" "$url"
    mv "$archive.part" "$archive"
fi
got=$(sha256sum "$archive" | cut -d' ' -f1)
if [ "$got" != "$sha" ]; then
    echo "$archive: SHA-256 $got, pinned $sha" >&2
    exit 1
fi
rm -rf "$work/SDL3-$version" "$work/build" "$prefix"
tar -xzf "$archive" -C "$work"
cmake -S "$work/SDL3-$version" -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_INSTALL_LIBDIR=lib -DSDL_STATIC=OFF -DSDL_TEST_LIBRARY=OFF
# SDL leaves out a video backend whose headers are missing, without an error. The app needs X11 and Wayland, both
# opened at run time.
config="$work/build/include-config-release/build_config/SDL_build_config.h"
for define in SDL_VIDEO_DRIVER_X11_DYNAMIC SDL_VIDEO_DRIVER_WAYLAND_DYNAMIC SDL_VIDEO_DRIVER_WAYLAND_DYNAMIC_LIBDECOR; do
    if ! grep -q "^#define $define " "$config"; then
        echo "$config does not define $define" >&2
        exit 1
    fi
done
cmake --build "$work/build"
cmake --install "$work/build"
