#!/usr/bin/env bash
# The decoders of the player's own music (MUSIC: MY MUSIC): FFmpeg's for MP3, AAC, ALAC, Vorbis, Opus and FLAC.
#   tools/build_user_music.sh [--force]        .deps/user-music-vita/user_music.suprx, a module that the VPK brings along and the
#                                              game loads only while such music plays (./build.sh runs it; without it the option
#                                              finds nothing to play with)
#   tools/build_user_music.sh --host [--force] .deps/user-music-host: the same as a library for tools/check_user_music.sh, with
#                                              the address sanitizer. --host-fast: without it, to measure
# FFmpeg is LGPL 2.1 or later: the source of tools/build_ffmpeg_vita.sh with tools/ffmpeg-music-tables.patch on top.
set -euo pipefail

REPO="$(cd "$(dirname "$0")/.." && pwd)"
VER=7.1.1
TARBALL="ffmpeg-$VER.tar.xz"
URL="https://ffmpeg.org/releases/$TARBALL"
EXPECTED_SHA256=733984395e0dbbe5c046abda2dc49a5544e7e0e1e2366bba849222ae9e3a03b1
PATCHES=("$REPO/tools/ffmpeg-bink-rows.patch" "$REPO/tools/ffmpeg-music-tables.patch")
MODULE="$REPO/src/user_music_module"
JOBS="${JOBS:-4}"

kind=vita force=0
for arg in "$@"; do
    case "$arg" in
        --host) kind=host ;;
        --host-fast) kind=host-fast ;;
        --force) force=1 ;;
        *) echo "usage: tools/build_user_music.sh [--host|--host-fast] [--force]" >&2; exit 2 ;;
    esac
done

sha256() { if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1"; else shasum -a 256 "$1"; fi | awk '{print $1}'; }
sha256in() { if command -v sha256sum >/dev/null 2>&1; then sha256sum; else shasum -a 256; fi | awk '{print $1}'; }
all() { local f; for f in "$@"; do sha256 "$f"; done | sha256in; }

DEPS="$REPO/.deps"
DL="$DEPS/downloads/$TARBALL"
mkdir -p "$DEPS/downloads"
RECIPE=3 # Another number whenever the way FFmpeg is configured below changes
[ $kind != vita ] || RECIPE=4
KEY="$RECIPE$(all "${PATCHES[@]}")"
MKEY="$KEY$(all "$REPO/tools/build_user_music.sh" "$MODULE"/module.c "$MODULE"/no_libc.c "$MODULE"/not_needed.c "$MODULE"/user_music_module.h "$MODULE"/module.yml)"
PREFIX="$DEPS/user-music-$kind"
BLD="$DEPS/ffmpeg-build/user-music-$kind-$(printf %s "$KEY" | cut -c1-16)"

if [ $force = 0 ] && [ "$(cat "$PREFIX/built" 2>/dev/null || true)" = "$MKEY" ]; then
    echo "The decoders of MY MUSIC are up to date: $PREFIX"
    exit 0
fi

if [ $kind = vita ]; then
    for sdk in "${VITASDK:-}" "$DEPS/vitasdk" "$(dirname "$(dirname "$(command -v arm-vita-eabi-gcc || echo /none/none)")")"; do
        [ -n "$sdk" ] && [ -x "$sdk/bin/arm-vita-eabi-gcc" ] && break
        sdk=""
    done
    [ -n "$sdk" ] || { echo "VitaSDK not found: set VITASDK or run ./build.sh sdk" >&2; exit 1; }
    export VITASDK="$sdk" PATH="$sdk/bin:$PATH"
fi

if [ ! -f "$BLD/done" ]; then
    if [ ! -f "$DL" ]; then
        echo "Fetching $URL"
        curl -fSL --retry 3 -o "$DL.part" "$URL"
        mv "$DL.part" "$DL"
    fi
    if [ "$(sha256 "$DL")" != "$EXPECTED_SHA256" ]; then
        echo "$DL is not the released file (SHA-256 differs). Delete it and start again." >&2
        exit 1
    fi
    SRC="$DEPS/ffmpeg-src/$(printf %s "$KEY" | cut -c1-12)/ffmpeg-$VER"
    if [ ! -f "$SRC/.patched" ]; then
        [ ! -e "$SRC" ] || { echo "$SRC is only half made. Delete it and start again." >&2; exit 1; }
        new="$(dirname "$SRC")/new-$$" # moved into place when it is whole: two of these may run at the same time
        mkdir -p "$new"
        tar -xJf "$DL" -C "$new"
        for p in "${PATCHES[@]}"; do patch -s --batch --forward -p1 -d "$new/ffmpeg-$VER" < "$p"; done
        touch "$new/ffmpeg-$VER/.patched"
        [ -f "$SRC/.patched" ] || mv "$new/ffmpeg-$VER" "$SRC"
    fi
    case $kind in
        vita) target=(--enable-cross-compile --cross-prefix=arm-vita-eabi- --target-os=none --arch=arm --cpu=cortex-a9 --enable-neon
                      --disable-runtime-cpudetect --extra-ldflags=-Wl,-q --optflags=-O2
                      "--extra-cflags=-mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -D__vita__ -ffunction-sections -fdata-sections -Wno-incompatible-pointer-types") ;;
        host) target=(--disable-asm "--extra-cflags=-fsanitize=address -g" --extra-ldflags=-fsanitize=address) ;;
        host-fast) target=(--disable-asm) ;; # C alone, as a bound for the console
    esac
    mkdir -p "$BLD"
    ( cd "$BLD"
      "$SRC/configure" --prefix="$PREFIX" "${target[@]}" \
        --enable-static --disable-shared --disable-everything --disable-autodetect --disable-programs --disable-doc \
        --disable-network --disable-avdevice --disable-avformat --disable-swscale --disable-avfilter --disable-postproc \
        --enable-small --disable-pthreads --disable-debug --disable-symver --malloc-prefix=um_ \
        --enable-decoder=mp3float,aac,alac,vorbis,opus,flac > configure.out
      make -j"$JOBS" > make.out 2>&1 || { tail -30 make.out >&2; exit 1; } )
    touch "$BLD/done"
fi

mkdir -p "$PREFIX"
libs=("$BLD/libavcodec/libavcodec.a" "$BLD/libswresample/libswresample.a" "$BLD/libavutil/libavutil.a")
SRC="$(sed -n 's/^SRC_PATH=//p' "$BLD/ffbuild/config.mak")"
inc=(-I"$BLD" -I"$SRC" -I"$MODULE")
if [ $kind = vita ]; then
    cc=(arm-vita-eabi-gcc -O2 -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -ffunction-sections -fdata-sections -Wall -Wextra -Wno-unused-parameter)
    "${cc[@]}" "${inc[@]}" -c "$MODULE/module.c" -o "$BLD/module.o"
    "${cc[@]}" -fno-builtin -fno-tree-loop-distribute-patterns -Wno-builtin-declaration-mismatch -c "$MODULE/no_libc.c" -o "$BLD/no_libc.o"
    "${cc[@]}" "${inc[@]}" -Wno-builtin-declaration-mismatch -c "$MODULE/not_needed.c" -o "$BLD/not_needed.o"
    "${cc[@]}" -Wl,-q,--gc-sections -Wl,-Map="$BLD/module.map" -nostartfiles -nostdlib -Wl,-e,module_start,-u,module_stop "$BLD/module.o" \
        "$BLD/no_libc.o" "$BLD/not_needed.o" -Wl,--start-group "${libs[@]}" -Wl,--end-group -lm -lgcc -o "$BLD/user_music.elf"
    vita-elf-create -n -e "$MODULE/module.yml" "$BLD/user_music.elf" "$BLD/user_music.velf" > "$BLD/velf.out"
    vita-make-fself -c "$BLD/user_music.velf" "$PREFIX/user_music.suprx" > "$BLD/fself.out"
    arm-vita-eabi-size "$BLD/user_music.elf"
else
    flags=(-O2); [ $kind = host-fast ] || flags=(-O1 -g -fsanitize=address,undefined)
    cc "${flags[@]}" "${inc[@]}" -c "$MODULE/module.c" -o "$BLD/module.o"
    cc "${flags[@]}" "${inc[@]}" -c "$MODULE/not_needed.c" -o "$BLD/not_needed.o"
    cp "${libs[@]}" "$BLD/module.o" "$BLD/not_needed.o" "$PREFIX/"
fi
cp "$SRC/COPYING.LGPLv2.1" "$PREFIX/"
printf %s "$MKEY" > "$PREFIX/built"
echo "FFmpeg $VER for MY MUSIC is in $PREFIX"
