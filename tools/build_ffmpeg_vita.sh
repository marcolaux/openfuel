#!/usr/bin/env bash
# The Bink decoder that plays the films of the copied game on the console: a small static FFmpeg in .deps/ffmpeg-vita.
#   tools/build_ffmpeg_vita.sh [--force]        for the PS Vita (./build.sh runs it; without it the VPK plays no films)
#   tools/build_ffmpeg_vita.sh --host [--force] for this computer, into .deps/ffmpeg-host (tools/check_bink.sh)
# FFmpeg is LGPL 2.1 or later. Its source is fetched from ffmpeg.org, checked, and changed by tools/ffmpeg-bink-rows.patch.
set -euo pipefail

REPO="$(cd "$(dirname "$0")/.." && pwd)"
VER=7.1.1
TARBALL="ffmpeg-$VER.tar.xz"
URL="https://ffmpeg.org/releases/$TARBALL"
EXPECTED_SHA256=733984395e0dbbe5c046abda2dc49a5544e7e0e1e2366bba849222ae9e3a03b1
PATCH="$REPO/tools/ffmpeg-bink-rows.patch"
JOBS="${JOBS:-4}"

host=0 force=0
for arg in "$@"; do
    case "$arg" in
        --host) host=1 ;;
        --force) force=1 ;;
        *) echo "usage: tools/build_ffmpeg_vita.sh [--host] [--force]" >&2; exit 2 ;;
    esac
done

sha256() { if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1"; else shasum -a 256 "$1"; fi | awk '{print $1}'; }

DEPS="$REPO/.deps"
DL="$DEPS/downloads/$TARBALL"
# A changed patch or script gets folders of its own, so nothing old is linked by mistake
KEY="$(sha256 "$PATCH")$(sha256 "$REPO/tools/build_ffmpeg_vita.sh")"
SRC="$DEPS/ffmpeg-src/$(sha256 "$PATCH" | cut -c1-12)/ffmpeg-$VER"
if [ $host = 1 ]; then PREFIX="$DEPS/ffmpeg-host"; else PREFIX="$DEPS/ffmpeg-vita"; fi
BLD="$DEPS/ffmpeg-build/$(basename "$PREFIX")-$(printf %s "$KEY" | cut -c60-76)"

if [ $force = 0 ] && [ "$(cat "$PREFIX/built" 2>/dev/null || true)" = "$KEY" ]; then
    echo "FFmpeg (Bink only) is up to date: $PREFIX"
    exit 0
fi

if [ $host = 0 ]; then
    for sdk in "${VITASDK:-}" "$DEPS/vitasdk" "$(dirname "$(dirname "$(command -v arm-vita-eabi-gcc || echo /none/none)")")"; do
        [ -n "$sdk" ] && [ -x "$sdk/bin/arm-vita-eabi-gcc" ] && break
        sdk=""
    done
    [ -n "$sdk" ] || { echo "VitaSDK not found: set VITASDK or run ./build.sh sdk" >&2; exit 1; }
    export PATH="$sdk/bin:$PATH"
fi

mkdir -p "$DEPS/downloads"
if [ ! -f "$DL" ]; then
    echo "Fetching $URL"
    curl -fSL --retry 3 -o "$DL.part" "$URL"
    mv "$DL.part" "$DL"
fi
if [ "$(sha256 "$DL")" != "$EXPECTED_SHA256" ]; then
    echo "$DL is not the released file (SHA-256 differs). Delete it and start again." >&2
    exit 1
fi

if [ ! -f "$SRC/.patched" ]; then
    [ ! -e "$SRC" ] || { echo "$SRC is only half made. Delete it and start again." >&2; exit 1; }
    new="$(dirname "$SRC")/new-$$" # moved into place when it is whole: two of these may run at the same time
    mkdir -p "$new"
    tar -xJf "$DL" -C "$new"
    patch -s --batch --forward -p1 -d "$new/ffmpeg-$VER" < "$PATCH"
    touch "$new/ffmpeg-$VER/.patched"
    mv "$new/ffmpeg-$VER" "$SRC"
fi

target=(--enable-cross-compile --cross-prefix=arm-vita-eabi- --target-os=none --arch=arm --cpu=cortex-a9 --enable-neon
        --disable-runtime-cpudetect --extra-ldflags=-Wl,-q
        "--extra-cflags=-mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -D__vita__ -Wno-incompatible-pointer-types")
[ $host = 0 ] || target=(--disable-asm) # the same transforms in C as on the console

mkdir -p "$BLD"
cd "$BLD"
"$SRC/configure" --prefix="$PREFIX" ${target[@]+"${target[@]}"} \
    --enable-static --disable-shared --disable-everything --disable-autodetect --disable-programs --disable-doc \
    --disable-network --disable-avdevice --disable-swscale --disable-swresample --disable-avfilter --disable-postproc \
    --disable-pthreads --disable-debug --disable-symver \
    --enable-demuxer=bink --enable-decoder=bink,binkaudio_dct,binkaudio_rdft > configure.out
make -j"$JOBS" > make.out 2>&1 || { tail -30 make.out >&2; exit 1; }
make install > install.out 2>&1
if [ $host = 0 ]; then # a mark for Linux in the assembler files; the linker warns that the console's own files lack it
    for lib in "$PREFIX"/lib/lib*.a; do arm-vita-eabi-objcopy --remove-section=.note.GNU-stack "$lib"; done
fi
cp "$SRC/COPYING.LGPLv2.1" "$PREFIX/"
printf %s "$KEY" > "$PREFIX/built"
echo "FFmpeg $VER (Bink only) is in $PREFIX"
