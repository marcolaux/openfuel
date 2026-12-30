#!/usr/bin/env bash
# Renders the reference poses in Vita3K and pairs each window screenshot with the retail PC capture of the same pose.
#
#   tools/run_refviews.sh [-n] [-p POSES] OUTDIR
#
#   -n        do not rebuild
#   -p POSES  pose list (format: samples/fuel_ingame/main.cpp, "Reference-pose capture mode").
#             Default: $FUEL_REF_DIR/refviews.txt
#   OUTDIR    receives <name>.png (960x544 picture without the window title), <name>_cmp.png (PC left, Vita right),
#             program.log and stats.txt (frame time, draws, triangles per pose; CATS = CPU time without the display wait, queue submit time and
#             draws/triangles per category)
#
# FUEL_REF_DIR (default ~/Projects/vita3k/runs/pc-reference) holds the retail screenshots <name>.png; they stay outside git.
# Only one emulator can use the shared data directory at a time: the script takes a lock and waits for it.
set -u
REPO="$(cd "$(dirname "$0")/.." && pwd)"
REF="${FUEL_REF_DIR:-$HOME/Projects/vita3k/runs/pc-reference}"
LOCK=/tmp/fuel-vita3k.lock
BUILD=1; POSES="$REF/refviews.txt"
while getopts "np:" o; do case "$o" in n) BUILD=0 ;; p) POSES="$OPTARG" ;; *) sed -n '2,15p' "$0"; exit 2 ;; esac; done
shift $((OPTIND - 1))
OUT="${1:?OUTDIR missing}"; mkdir -p "$OUT"
DATA="${VITA3K_DATA:-$HOME/Library/Application Support/Vita3K/Vita3K}"
V3K="${VITA3K_DIR:-$HOME/projects/vita3k}"
export PATH="$HOME/.local/bin:$PATH"
if [ "$BUILD" = 1 ]; then
	[ -f "$REPO/build/build.ninja" ] || cmake -S "$REPO" -B "$REPO/build" -G Ninja \
		-DCMAKE_TOOLCHAIN_FILE="$HOME/projects/vitasdk/share/vita.toolchain.cmake" >"$OUT/build.log" 2>&1 || exit 2
	nice -n 10 cmake --build "$REPO/build" -j 6 --target fuel_ingame.vpk-vpk >>"$OUT/build.log" 2>&1 || nice -n 10 cmake --build "$REPO/build" -j 6 >>"$OUT/build.log" 2>&1 || {
		tail -30 "$OUT/build.log" >&2; exit 2; }
fi
# The build runs outside the lock (builds may run in parallel); the emulator part re-enters this script inside it.
if [ "${FUEL_V3K_LOCKED:-}" != 1 ]; then FUEL_V3K_LOCKED=1 exec lockf -k "$LOCK" "$0" -n -p "$POSES" "$OUT"; fi
FLAG="$DATA/fs/ux0/data/fuelgx/refviews.txt"
rm -f "$DATA/fs/ux0/data/fuelgx/autotest.flag"
rm -f "$DATA"/fs/ux0/data/fuelgx/refview_shot_* "$DATA"/fs/ux0/data/fuelgx/refview_run_*
cp "$POSES" "$FLAG"
# Vita3K ignores the LOD bias of a texture: let the pixel shaders apply it (docs/SHADERS.md). FUEL_SHADER_LOD_BIAS=0 leaves it out.
LODBIAS_FLAG="$DATA/fs/ux0/data/fuelgx/shader_lod_bias.flag"
rm -f "$LODBIAS_FLAG"
[ "${FUEL_SHADER_LOD_BIAS:-1}" = 0 ] || : >"$LODBIAS_FLAG"
"$V3K/Vita3K.app/Contents/MacOS/Vita3K" -w -B Vulkan -l 2 --frontend sdl "$REPO/build/samples/fuel_ingame/fuel_ingame.vpk" >"$OUT/stdout.log" 2>&1 &
PID=$!
# A kill while the emulator writes its pipeline cache leaves a cut file, and then no later run starts: give it time to end.
stop_emulator() {
	kill -TERM $PID 2>/dev/null
	for _ in $(seq 50); do kill -0 $PID 2>/dev/null || return; sleep 0.2; done
	kill -KILL $PID 2>/dev/null
}
trap 'stop_emulator; rm -f "$FLAG" "$LODBIAS_FLAG" "$DATA"/fs/ux0/data/fuelgx/refview_shot_*' EXIT INT TERM
caffeinate -u -w $PID >/dev/null 2>&1 &
T0=$SECONDS
LIMIT=${FUEL_REFVIEW_SECONDS:-300}
# After "set film=N" a drive also gives a picture every N steps, <name>_000 and on.
for name in $(awk '$1=="set"{if($2=="default")film=0;else if(match($2,/(^|,)film=[0-9]+/)){t=substr($2,RSTART,RLENGTH);sub(/.*=/,"",t);film=t+0}}
	$1=="drive"&&film>0{n=int((int($6*60+0.5)-2)/film);for(k=0;k<n;k++)printf "%s_%03d\n",$2,k}
	$1=="pose"||$1=="cam"||$1=="drive"||$1=="screen"||$1=="snap"||$1=="race"||(($1=="flight"||$1=="count")&&NF>2){print $2}' "$POSES"); do
	while ! grep -aq "REFVIEW SHOW $name\$" "$OUT/stdout.log"; do
		WHY="emulator ended"; [ $((SECONDS - T0)) -lt $LIMIT ] || WHY="time limit of $LIMIT s (FUEL_REFVIEW_SECONDS)"
		kill -0 $PID 2>/dev/null && [ $((SECONDS - T0)) -lt $LIMIT ] || { echo "$WHY before $name" >&2; tail -5 "$OUT/stdout.log" >&2; exit 1; }
		sleep 0.2
	done
	sleep 0.5
	screencapture -x -o -l "$("$V3K/bin/winid" $PID)" "$OUT/$name.raw.png"
	touch "$DATA/fs/ux0/data/fuelgx/refview_shot_$name"
done
while ! grep -aq 'REFVIEW DONE' "$OUT/stdout.log" && kill -0 $PID 2>/dev/null && [ $((SECONDS - T0)) -lt $LIMIT ]; do sleep 0.2; done
CUT=""; grep -aq 'REFVIEW DONE' "$OUT/stdout.log" || CUT="emulator ended or time limit of $LIMIT s (FUEL_REFVIEW_SECONDS) before the last command"
kill -TERM $PID 2>/dev/null
grep -aE '\[(fuel_ingame|fuelgx)\]' "$OUT/stdout.log" >"$OUT/program.log"
grep -aoE 'REFVIEW (STATS|CATS|PROPS|RUN|TOUR|SLOW|JUMP).*' "$OUT/stdout.log" | tee "$OUT/stats.txt"
mv "$DATA"/fs/ux0/data/fuelgx/refview_run_*.csv "$OUT"/ 2>/dev/null # frame times of the "run" and "tour" commands
python3 "$REPO/tools/pair_refviews.py" "$OUT" "$REF"
RC=$?
# The lake south of the first camp is under mist cards (docs/WORLD_OBJECTS.md).
if grep -q '^REFVIEW STATS south .* billboards=0$' "$OUT/stats.txt"; then echo "FAIL: no mist cards in the south view" >&2; RC=1; fi
# What the program itself found wrong, as in run_vita3k.sh
if grep -a 'FAIL' "$OUT/program.log" >&2; then RC=1; fi
if [ -n "$CUT" ]; then echo "FAIL: $CUT" >&2; RC=1; fi
exit $RC
