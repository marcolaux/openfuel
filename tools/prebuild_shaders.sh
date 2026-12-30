#!/usr/bin/env bash
# Compiles, in Vita3K, every program variant the three quality presets can ask for, so that the console compiles none during
# play, and packs them into shadercache/shadervariants.pack (src/gxm_shader_build.cpp, PrebuildVariants).
#
#   tools/prebuild_shaders.sh [-n] [-l] [-u] [-p PARTS] [OUTDIR]
#
#   -n   do not rebuild
#   -l   the programs of the emulator mode (mip bias in the shaders) instead of the ones of the console
#   -u   also upload shadercache.pack, index.txt and shadervariants.pack to the console ($VITA_HOST, see tools/local.env.example)
#   -p   stop after this many launches of 1500 programs each (default 12) and pack what exists; the presets come in the
#        order Performance, Quality, Original
#
# Exit 0: every program is there. 1: one does not compile, or the program ended early. 2: cannot start. 4: stopped at the limit
# of -p, what exists is packed all the same.
#
# Run it again after every change of the shader requests, the translator, the variants or the presets: programs that are
# already in the cache folder are kept, only new ones are compiled. A run that still misses one logs "shader MISS", and
# tools/check_fuel_ingame.py fails on it.
# Uses the emulator data directory $VITA3K_DATA and takes the lock of the emulator like tools/run_refviews.sh.
set -u
REPO="$(cd "$(dirname "$0")/.." && pwd)"
DATA="${VITA3K_DATA:-$HOME/Library/Application Support/Vita3K/Vita3K}"
V3K="${VITA3K_DIR:-$HOME/projects/vita3k}"
export PATH="$HOME/.local/bin:$PATH"
. "$REPO/tools/local_env.sh"
BUILD=1; BIAS=0; UPLOAD=0; PARTS=12
while getopts "nlup:" o; do case "$o" in n) BUILD=0 ;; l) BIAS=1 ;; u) UPLOAD=1 ;; p) PARTS="$OPTARG" ;; *) sed -n '2,20p' "$0"; exit 2 ;; esac; done
shift $((OPTIND - 1))
OUT="${1:-${TMPDIR:-/tmp}/fuel-prebuild-shaders}"; mkdir -p "$OUT"
if [ "$BUILD" = 1 ]; then
	nice -n 10 cmake --build "$REPO/build" -j 4 --target fuel_ingame.vpk-vpk >"$OUT/build.log" 2>&1 || { tail -30 "$OUT/build.log" >&2; exit 2; }
fi
ARGS="-n -p $PARTS"; [ "$BIAS" = 1 ] && ARGS="$ARGS -l"; [ "$UPLOAD" = 1 ] && ARGS="$ARGS -u"
# shellcheck disable=SC2086
if [ "${FUEL_V3K_LOCKED:-}" != 1 ]; then FUEL_V3K_LOCKED=1 exec lockf -k /tmp/fuel-vita3k.lock "$0" $ARGS "$OUT"; fi

FX="$DATA/fs/ux0/data/fuelgx"
[ ! -f "$FX/perf.cfg" ] || { echo "$FX/perf.cfg would change the presets, move it away first" >&2; exit 2; }
FLAG="$FX/prebuild_shaders.flag"; LODBIAS="$FX/shader_lod_bias.flag"; LIST="$FX/shadervariants.txt"
PID=
stop_emulator() {
	[ -n "$PID" ] || return
	kill -TERM "$PID" 2>/dev/null
	for _ in $(seq 50); do kill -0 "$PID" 2>/dev/null || return; sleep 0.2; done
	kill -KILL "$PID" 2>/dev/null
}
trap 'stop_emulator; rm -f "$FLAG" "$LODBIAS" "$LIST"' EXIT INT TERM
rm -f "$LIST" "$LODBIAS" "$FX/refviews.txt" "$FX/autotest.flag"
[ "$BIAS" = 0 ] || : >"$LODBIAS"
: >"$FLAG"
DONE=0
for part in $(seq "$PARTS"); do
	LOG="$OUT/part$part.log"
	"$V3K/Vita3K.app/Contents/MacOS/Vita3K" -w -B Vulkan -l 2 --frontend sdl "$REPO/build/samples/fuel_ingame/fuel_ingame.vpk" >"$LOG" 2>&1 &
	PID=$!
	T0=$SECONDS
	while kill -0 "$PID" 2>/dev/null && ! grep -aq 'PREBUILD \(DONE\|PART\)' "$LOG" && [ $((SECONDS - T0)) -lt 3600 ]; do sleep 0.5; done
	stop_emulator; PID=
	grep -aoE 'shader prebuild: (complete|to be|variant|[0-9]+ pairs).*|FAIL shader variant.*' "$LOG"
	grep -aq 'PREBUILD DONE' "$LOG" && { DONE=1; break; }
	grep -aq 'PREBUILD PART' "$LOG" || { echo "the program ended before its time, see $LOG" >&2; exit 1; }
done
[ -s "$LIST" ] || { echo "no list of programs" >&2; exit 1; }
cp "$LIST" "$OUT/shadervariants.txt"
if grep -aq 'FAIL shader variant' "$OUT"/part*.log; then echo "some programs cannot be built" >&2; exit 1; fi
RC=0; [ "$DONE" = 1 ] || { echo "not complete: run it again for the rest" >&2; RC=4; }
[ "$BIAS" = 0 ] || exit $RC # the emulator reads loose files fast enough
UP=(); [ "$UPLOAD" = 1 ] && UP=(--vita)
python3 -I "$REPO/tools/pack_shadercache.py" --cache-dir "$FX/shadercache" --list "$LIST" ${UP[@]+"${UP[@]}"} || exit 1
exit $RC
