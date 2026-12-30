#!/usr/bin/env bash
# The player's own music with the real decoders on this computer (tools/build_user_music.sh --host and --host-fast; the test
# without them is tests/user_music_test.cpp in tools/run_host_tests.sh). Makes tones with ffmpeg, decodes all, then damaged ones.
#   tools/check_user_music.sh sound            each format under the sanitizers: must give a tone of 440 Hz
#   tools/check_user_music.sh damaged [N] [S]  N damaged files (default 300) from seed S under the sanitizers
#   tools/check_user_music.sh play             the whole player over a folder with good and damaged files
#   tools/check_user_music.sh speed            decode time for each format
set -euo pipefail
cd "$(dirname "$0")/.."
work=.deps/check-user-music
tones="$work/tones"
mkdir -p "$work"
what="${1:-sound}"
kind=host; [ "$what" != speed ] || kind=host-fast
lib=".deps/user-music-$kind"
[ -f "$lib/built" ] || { echo "First: tools/build_user_music.sh --$kind" >&2; exit 1; }
flags=(-O2); [ $kind = host-fast ] || flags=(-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined)
program="$work/check-$kind"
sources=(tests/user_music_check.cpp src/user_music.cpp src/user_music_files.cpp src/user_music_sound.cpp src/fuel_audio.cpp src/dpc_mesh.cpp)
stale=0
for f in "${sources[@]}" src/user_music_*.h include/fuelgx/user_music.h "$lib/built"; do [ "$program" -nt "$f" ] || stale=1; done
if [ $stale = 1 ]; then
    c++ -std=c++17 -Wall -Wextra "${flags[@]}" -Iinclude -Isrc "${sources[@]}" "$lib"/*.o "$lib"/*.a -o "$program.$$" 2> >(grep -v "^ld: warning" >&2)
    mv "$program.$$" "$program"
fi
[ -f "$tones/wav_16_44.wav" ] || samples/user_music_probe/make_tones.sh "$tones" > /dev/null
case "$what" in
    sound)
        USER_MUSIC_ARENA=1 "$program" files "$tones"/* | tee "$work/arena.txt"
        "$program" files "$tones"/* > "$work/sound.txt"
        [ "$(grep -c 'bad 0 .*tone  440 Hz' "$work/sound.txt")" = "$(ls "$tones" | wc -l | tr -d ' ')" ] &&
            [ "$(grep -c 'bad 0 .*tone  440 Hz' "$work/arena.txt")" = "$(ls "$tones" | wc -l | tr -d ' ')" ] || { echo "NOT GOOD"; exit 1; } ;;
    damaged)
        python3 -I tools/damage_files.py "$tones" "$work/damaged-${3:-1}" "${2:-300}" "${3:-1}"
        "$program" files "$work/damaged-${3:-1}"/* > "$work/damaged-${3:-1}.txt" 2>&1 || { tail -40 "$work/damaged-${3:-1}.txt"; exit 1; }
        awk '/left out|refused/ {n++} / bad [1-9]/ {b++} END {print NR " damaged files: " n+0 " left out, " b+0 " with gaps, no fault"}' "$work/damaged-${3:-1}.txt" ;;
    play)
        python3 -I tools/damage_files.py "$tones" "$work/mixed" 20 7
        cp "$tones"/* "$work/mixed/"
        USER_MUSIC_LOG=1 "$program" play "$work/mixed" 20 3 ;;
    speed) "$program" files "$tones"/* ;;
    *) echo "sound, damaged, play or speed" >&2; exit 2 ;;
esac
echo "check_user_music $what: ok"
