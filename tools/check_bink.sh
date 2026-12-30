#!/usr/bin/env bash
# Checks the port's Bink decoder (src/bink_pipeline.cpp, tools/ffmpeg-bink-rows.patch) against the ffmpeg installed on this
# computer: every picture of every film must be the same, bit by bit.
#   tools/check_bink.sh /path/to/FUEL/VIDEOS/720P [film ...]       needs ffmpeg, writes only to .deps/
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
[ $# -ge 1 ] && command -v ffmpeg >/dev/null || { sed -n 2,5p "$0" >&2; exit 2; }
folder="$1"; shift
"$root/tools/build_ffmpeg_vita.sh" --host
out="$root/.deps/check-bink"; mkdir -p "$out"
lib="$root/.deps/ffmpeg-host"
"${CXX:-c++}" -std=c++17 -Wall -Wextra -O2 -g ${SANITIZE:+-fsanitize=$SANITIZE} -DFUELGX_HAVE_FFMPEG=1 -I"$root/include" -I"$root/src" -I"$lib/include" \
    "$root/tools/check_bink.cpp" "$root/src/bink_pipeline.cpp" \
    "$lib/lib/libavformat.a" "$lib/lib/libavcodec.a" "$lib/lib/libavutil.a" -pthread -lm -o "$out/check_bink"
if [ $# = 0 ]; then set -- "$folder"/*.[bB][iI][kK]; else set -- "${@/#/$folder/}"; set -- "${@/%/.bik}"; fi
bad=0
for film in "$@"; do
    name="$(basename "${film%.*}")"
    ffmpeg -v error -threads 1 -i "$film" -map 0:v:0 -f framecrc - | awk -F', *' '!/^#/ { print n++, $5, $6 }' > "$out/$name.want"
    "$out/check_bink" "$film" "${WORKERS:-3}" "${PICTURES:-7}" > "$out/$name.got" 2> "$out/$name.txt"
    if cmp -s "$out/$name.want" "$out/$name.got"; then same="same"; else same="DIFFERENT"; bad=1; fi
    if grep -q "SOUND REFUSED" "$out/$name.txt"; then bad=1; fi
    echo "$name: $same, $(cat "$out/$name.txt")"
done
exit $bad
