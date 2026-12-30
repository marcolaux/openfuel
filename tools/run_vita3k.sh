#!/usr/bin/env bash
# Build the GXM smoke test, install it into Vita3K, run it for N seconds, collect log + screenshot.
#
#   tools/run_vita3k.sh [-a gxm_smoke|backend_boot|backend_draw2d|backend_draw3d|backend_texture|
#                          backend_quadpool|backend_targets|backend_shaders|backend_gameshader|backend_uniprobe|backend_engine|backend_dpc] [-t SECONDS] [-b vulkan|opengl] [-n] [OUTDIR]
#
#   -a APP the sample to run (default gxm_smoke). backend_boot: takes two window screenshots (screenshot_phase1.png
#          when the "phase 1" line appears, screenshot.png 1 s after the "HOLD start" line) and checks them with
#          tools/check_backend_boot.py; the program ends by itself ("done" line), the script then closes the emulator.
#
#          backend_draw2d: draws the fixed 2D scene (untextured shapes and two textured quads); one window screenshot
#          1 s after the "HOLD start" line, checked with tools/check_backend_draw2d.py; the program ends by itself.
#          backend_draw3d: the 3D mesh self-test (Direct3D convention matrices through the interface setters), five
#          phases that differ in SetClipFixup / viewport; one window screenshot per phase (screenshot_<phase>.png, 1 s after the
#          "SELFTEST3D SHOW <phase>" line), checked with tools/check_backend_draw3d.py (needs -t 110).
#          backend_quadpool: quad pool / record draws and buffer lock tests; one window screenshot 1 s after the
#          "HOLD start" line, checked with tools/check_backend_quadpool.py; the program ends by itself.
#          backend_texture: one window screenshot 1 s after the "SHOW start" line; tools/check_backend_texture.py reads
#          it together with the program's SELFTEST PROBE lines.
#          backend_targets: render targets, viewport / scissor, draw queue, depth test; one window screenshot 1 s after the
#          "HOLD start" line, checked with tools/check_backend_targets.py; the program ends by itself.
#          backend_shaders: runs tools/check_backend_shaders.py (stages data, several launches, about 12 min first boot);
#          its own options follow a "--" (e.g. -a backend_shaders -- --lock --cold-boot). cg_batch is run by tools/cg_batch.py.
#
#          backend_uniprobe: which operator forms of translated-style vertex programs read the "c" array per channel; one window
#          screenshot 1 s after "UNIPROBE SHOW", checked with tools/check_backend_uniprobe.py (-t 60).
#
#          backend_gameshader: real translated game shaders: eleven picture phases (one window screenshot each, 1 s after
#          "GAMESHADER SHOW <phase>", checked with tools/check_backend_gameshader.py), then the coverage pass over every
#          (vertex, pixel, declaration) triple of the technique table. Needs the cache of backend_shaders. Use a long -t (900).
#
#   -t N   run time in seconds before the emulator is closed (default 40)
#   -b X   renderer back end (default Vulkan)
#   -s N   seconds after the start at which the window screenshot is taken (default: 2 s after the STEP 5 line appears; a number = fixed time)
#   -y     run with surface sync ON (GPU results written back to guest memory; needed for the CPU readback
#          probes of step 5). Uses a private copy of config.yml in OUTDIR; the real one is not touched.
#   -n     do not rebuild
#   OUTDIR default: ${TMPDIR:-/tmp}/fuel-vita3k-run-<timestamp>
#
# Environment:
#   VITA3K_DIR   directory holding Vita3K.app (and dl/PSVUPDAT.PUP, dl/PSP2UPDAT_fonts.PUP). Default ~/projects/vita3k
#   VITA3K_DATA  emulator data directory. Default ~/Library/Application Support/Vita3K/Vita3K
#
# Exit status: 0 = ran, no FAIL line; 1 = the program printed a FAIL line; 2 = set-up / build problem;
#              3 = the program never started (no "[gxm_smoke] start" line).
# The program prints "STEP n PASS/FAIL ..." lines; the script lists them.
#
# Notes: libshacccg.suprx is NOT part of the firmware. It is copied to <data>/fs/ur0/data only if it is
# already there or inside the emulator's own vs0; the script never fetches or copies it from anywhere else.
# The screenshot is of the emulator window only (screencapture -l), never of the whole screen.
set -u

REPO="$(cd "$(dirname "$0")/.." && pwd)"
VITA3K_DIR="${VITA3K_DIR:-$HOME/projects/vita3k}"
DATA="${VITA3K_DATA:-$HOME/Library/Application Support/Vita3K/Vita3K}"
APP="$VITA3K_DIR/Vita3K.app/Contents/MacOS/Vita3K"
SECS=40; SECS_EXPLICIT=0; BACKEND=Vulkan; BUILD=1; SHOT=auto; SYNC=0; APPNAME=gxm_smoke

while getopts "a:t:s:b:nyh" o; do
	case "$o" in
		a) APPNAME="$OPTARG" ;;
		t) SECS="$OPTARG"; SECS_EXPLICIT=1 ;;
		s) SHOT="$OPTARG" ;;
		b) case "$OPTARG" in [vV]*) BACKEND=Vulkan ;; [oO]*) BACKEND=OpenGL ;; *) echo "bad -b" >&2; exit 2 ;; esac ;;
		n) BUILD=0 ;;
		y) SYNC=1 ;;
		*) sed -n '2,33p' "$0"; exit 2 ;;
	esac
done
[ "$SECS_EXPLICIT" = 0 ] && [ "$APPNAME" = fuel_ingame ] && SECS=90
shift $((OPTIND - 1))
# backend_shaders drives the emulator itself (several launches, result evaluation): tools/check_backend_shaders.py, its options follow.
[ "$APPNAME" = backend_shaders ] && exec python3 -I "$REPO/tools/check_backend_shaders.py" "$@"
if [ "$APPNAME" != backend_gameshader ] && [ "$APPNAME" != backend_uniprobe ] && [ "$APPNAME" != backend_engine ] && [ "$APPNAME" != fuel_boot ] && [ "$APPNAME" != fuel_ingame ] && [ "$APPNAME" != backend_dpc ] && [ "$APPNAME" != backend_dpc3d ]; then
case "$APPNAME" in gxm_smoke|backend_boot|backend_draw2d|backend_draw3d|backend_texture|backend_quadpool|backend_targets|backend_shaders) ;; *) echo "unknown sample $APPNAME" >&2; exit 2 ;; esac
fi
VPK="$REPO/build/samples/$APPNAME/$APPNAME.vpk"
OUT="${1:-${TMPDIR:-/tmp}/fuel-vita3k-run-$(date +%Y%m%d-%H%M%S)}"
mkdir -p "$OUT" || exit 2

[ -x "$APP" ] || { echo "Vita3K not found at $APP (see docs/BUILD.md, Running in Vita3K)" >&2; exit 2; }

# 1. build
if [ "$BUILD" = 1 ]; then
	if [ ! -f "$REPO/build/build.ninja" ]; then
		cmake -S "$REPO" -B "$REPO/build" -G Ninja \
			-DCMAKE_TOOLCHAIN_FILE="$HOME/projects/vitasdk/share/vita.toolchain.cmake" >"$OUT/build.log" 2>&1 || { echo "cmake failed, see $OUT/build.log" >&2; exit 2; }
	fi
	cmake --build "$REPO/build" >>"$OUT/build.log" 2>&1 || { echo "build failed, see $OUT/build.log" >&2; tail -20 "$OUT/build.log" >&2; exit 2; }
fi
[ -f "$VPK" ] || { echo "no $VPK" >&2; exit 2; }

# 2. firmware (first run only): main firmware and font package, from the packages downloaded by hand once.
if [ ! -f "$DATA/fs/vs0/sys/external/libc.suprx" ] || [ ! -d "$DATA/fs/sa0" ]; then
	for pup in PSVUPDAT.PUP PSP2UPDAT_fonts.PUP; do
		[ -f "$VITA3K_DIR/dl/$pup" ] || { echo "firmware not installed and $VITA3K_DIR/dl/$pup missing" >&2; exit 2; }
		"$APP" --firmware "$VITA3K_DIR/dl/$pup" >>"$OUT/firmware.log" 2>&1 || { echo "firmware install failed, see $OUT/firmware.log" >&2; exit 2; }
	done
fi

# 3. Cg compiler module: only from places that are already the emulator's own.
UR0DATA="$DATA/fs/ur0/data"
mkdir -p "$UR0DATA"
if [ ! -f "$UR0DATA/libshacccg.suprx" ] && [ -f "$DATA/fs/vs0/sys/external/libshacccg.suprx" ]; then
	cp "$DATA/fs/vs0/sys/external/libshacccg.suprx" "$UR0DATA/"
fi
if [ -f "$UR0DATA/libshacccg.suprx" ]; then echo "libshacccg.suprx present in emulator ur0:/data"
else echo "NOTE: libshacccg.suprx is not in $UR0DATA (the firmware does not contain it); the program will stop at step 3 (compiler load) and keep the CPU pattern on screen" >&2; fi

# 4. helper that finds the emulator window id (compiled once)
WINID="$VITA3K_DIR/bin/winid"
if [ ! -x "$WINID" ]; then
	mkdir -p "$VITA3K_DIR/bin"
	cat >"$VITA3K_DIR/bin/winid.swift" <<'EOF'
import CoreGraphics
import Foundation
let pid = Int32(CommandLine.arguments[1])!
let l = CGWindowListCopyWindowInfo([.excludeDesktopElements], kCGNullWindowID) as! [[String: Any]]
for w in l where (w[kCGWindowOwnerPID as String] as? Int32) == pid {
	let layer = (w[kCGWindowLayer as String] as? Int32) ?? 0
	let b = w[kCGWindowBounds as String] as! [String: Any]
	if layer == 0 && (b["Width"] as! Double) >= 400 && (b["Height"] as! Double) > 100 {
		print(w[kCGWindowNumber as String]!); break
	}
}
EOF
	swiftc -O -o "$WINID" "$VITA3K_DIR/bin/winid.swift" >"$OUT/swiftc.log" 2>&1 || { echo "cannot build winid, see $OUT/swiftc.log" >&2; WINID=""; }
fi

# 5. install + start. With --frontend sdl the content path is installed and booted in one go, no clicks.
#    -w: do not modify the emulator's config.yml.
CFGARGS=()
if [ "$SYNC" = 1 ]; then
	sed 's/^disable-surface-sync:.*/disable-surface-sync: false/' "$DATA/config.yml" >"$OUT/config.yml"
	CFGARGS=(-c "$OUT/config.yml" -f)
fi
CAFFEINATE_PID=""
if command -v caffeinate >/dev/null 2>&1; then
	caffeinate -u -t "$((SECS + 15))" >/dev/null 2>&1 &
	CAFFEINATE_PID=$!
fi
AUTOTEST_FLAG=""
if [ "$APPNAME" = fuel_ingame ]; then
	mkdir -p "$DATA/fs/ux0/data/fuelgx"
	AUTOTEST_FLAG="$DATA/fs/ux0/data/fuelgx/autotest.flag"
	printf '1\n' >"$AUTOTEST_FLAG"
	# Vita3K ignores the LOD bias of a texture: let the pixel shaders apply it (docs/SHADERS.md). FUEL_SHADER_LOD_BIAS=0 leaves it out.
	LODBIAS_FLAG="$DATA/fs/ux0/data/fuelgx/shader_lod_bias.flag"
	rm -f "$LODBIAS_FLAG"
	[ "${FUEL_SHADER_LOD_BIAS:-1}" = 0 ] || : >"$LODBIAS_FLAG"
	trap 'rm -f "$LODBIAS_FLAG"; [ -n "$AUTOTEST_FLAG" ] && rm -f "$AUTOTEST_FLAG"' EXIT INT TERM
fi
"$APP" -w ${CFGARGS[@]+"${CFGARGS[@]}"} -B "$BACKEND" -l 2 --frontend sdl "$VPK" >"$OUT/vita3k_stdout.log" 2>&1 &
PID=$!
# Screenshot: if -s was not given, wait for the program's "STEP 5" line (printed at render-loop frame 3) and
# take it 2 s later, so the shot shows step-5 frames; fall back to the time limit. With -s N, fixed time.
# backend_boot: see take_shot calls below.
take_shot() {  # take_shot FILE
	local wid=""
	[ -n "$WINID" ] && wid="$("$WINID" "$PID" 2>/dev/null)"
	if [ -n "$wid" ]; then
		screencapture -x -o -l "$wid" "$1" 2>>"$OUT/screencapture.log" || echo "window screenshot failed (see $OUT/screencapture.log)" >&2
	else
		echo "no emulator window found; no screenshot" >&2
	fi
}
wait_line() {  # wait_line PATTERN MAXSECONDS: returns when the pattern is in the emulator output or the emulator has ended
	local t0=$SECONDS
	while [ $((SECONDS - t0)) -lt "$2" ] && kill -0 "$PID" 2>/dev/null && ! grep -aq "$1" "$OUT/vita3k_stdout.log" 2>/dev/null; do sleep 0.2; done
}
if [ "$APPNAME" = backend_boot ]; then
	T0=$SECONDS
	wait_line 'phase 1 (green)' $((SECS - 3))
	take_shot "$OUT/screenshot_phase1.png"
	wait_line 'HOLD start' $((SECS - (SECONDS - T0) - 2))
	sleep 1
	take_shot "$OUT/screenshot.png"
	wait_line 'backend_boot\] done' $((SECS - (SECONDS - T0)))
	sleep 1
elif [ "$APPNAME" = backend_draw2d ]; then
	T0=$SECONDS
	wait_line 'HOLD start' $((SECS - 3))
	sleep 1
	take_shot "$OUT/screenshot.png"
	wait_line 'backend_draw2d\] done' $((SECS - (SECONDS - T0)))
	sleep 1
elif [ "$APPNAME" = backend_targets ]; then
	T0=$SECONDS
	wait_line 'HOLD start' $((SECS - 3))
	sleep 1
	take_shot "$OUT/screenshot.png"
	wait_line 'backend_targets\] done' $((SECS - (SECONDS - T0)))
	sleep 1
elif [ "$APPNAME" = backend_quadpool ]; then
	T0=$SECONDS
	wait_line 'HOLD start' $((SECS - 3))
	sleep 1
	take_shot "$OUT/screenshot.png"
	wait_line 'backend_quadpool\] done' $((SECS - (SECONDS - T0)))
	sleep 1
elif [ "$APPNAME" = backend_draw3d ]; then
	# One screenshot per phase of the self-test, 1 s after its "SELFTEST3D SHOW <phase>" line.
	T0=$SECONDS
	for ph in shipped zero_to_w yflip vp_half vp01; do
		wait_line "SELFTEST3D SHOW $ph" $((SECS - (SECONDS - T0) - 3))
		sleep 1
		take_shot "$OUT/screenshot_$ph.png"
	done
	wait_line 'backend_draw3d\] done' $((SECS - (SECONDS - T0)))
	sleep 1
elif [ "$APPNAME" = backend_uniprobe ]; then
	T0=$SECONDS
	wait_line 'UNIPROBE SHOW' $((SECS - 3))
	sleep 1
	take_shot "$OUT/screenshot.png"
	wait_line 'backend_uniprobe\] done' $((SECS - (SECONDS - T0)))
	sleep 1
elif [ "$APPNAME" = backend_gameshader ]; then
	# One screenshot per picture phase, 1 s after its "GAMESHADER SHOW <phase>" line; the program then runs the coverage pass.
	T0=$SECONDS
	for ph in lit_a lit_b lit_c mat_dim mat_dr mat_dg mat_db mat_er mat_eg mat_eb fog_on alpha_test queued_3d skinned_mesh pixel_omni postfx; do
		wait_line "GAMESHADER SHOW $ph" $((SECS - (SECONDS - T0) - 3))
		sleep 1
		take_shot "$OUT/screenshot_$ph.png"
	done
	wait_line 'backend_gameshader\] done' $((SECS - (SECONDS - T0)))
	sleep 1
elif [ "$APPNAME" = backend_engine ]; then
	T0=$SECONDS
	wait_line 'HOLD start' $((SECS - 3))
	sleep 1
	take_shot "$OUT/screenshot.png"
	wait_line 'backend_engine\] done' $((SECS - (SECONDS - T0)))
	sleep 1
elif [ "$APPNAME" = fuel_boot ]; then
	T0=$SECONDS
	wait_line 'HOLD start' $((SECS - 3))
	sleep 1
	take_shot "$OUT/screenshot.png"
	wait_line 'fuel_boot\] done' $((SECS - (SECONDS - T0)))
	sleep 1
elif [ "$APPNAME" = fuel_ingame ]; then
	T0=$SECONDS
	for ph in menu_3d drive_start drive_active; do
		wait_line "INGAME SHOW $ph" $((SECS - (SECONDS - T0) - 3))
		sleep 1
		take_shot "$OUT/screenshot_$ph.png"
	done
	wait_line 'fuel_ingame\] done' $((SECS - (SECONDS - T0)))
	sleep 1
elif [ "$APPNAME" = backend_dpc ]; then
	T0=$SECONDS
	wait_line 'HOLD start' $((SECS - 3))
	sleep 1
	take_shot "$OUT/screenshot.png"
	wait_line 'backend_dpc\] done' $((SECS - (SECONDS - T0)))
	sleep 1
elif [ "$APPNAME" = backend_dpc3d ]; then
	T0=$SECONDS
	wait_line 'HOLD start' $((SECS - 3))
	sleep 1
	take_shot "$OUT/screenshot.png"
	wait_line 'backend_dpc3d\] done' $((SECS - (SECONDS - T0)))
	sleep 1
elif [ "$APPNAME" = backend_texture ]; then
	T0=$SECONDS
	wait_line 'SHOW start' $((SECS - 3))
	sleep 1
	take_shot "$OUT/screenshot.png"
	wait_line 'backend_texture\] done' $((SECS - (SECONDS - T0)))
	sleep 1
else
	if [ "$SHOT" = auto ]; then
		T0=$SECONDS
		while [ $((SECONDS - T0)) -lt $((SECS - 3)) ] && ! grep -aq 'STEP 5 ' "$OUT/vita3k_stdout.log" 2>/dev/null; do sleep 0.5; done
		sleep 2
		SHOT_AT=$((SECONDS - T0 + 2))
		[ "$SHOT_AT" -gt "$SECS" ] && SHOT_AT=$SECS
	else
		SHOT_AT=$((SECS > SHOT ? SHOT : SECS / 2))
		sleep "$SHOT_AT"
	fi
	take_shot "$OUT/screenshot.png"
	sleep $((SECS - SHOT_AT))
fi

# 6. close the emulator
kill -TERM "$PID" 2>/dev/null
for _ in $(seq 20); do kill -0 "$PID" 2>/dev/null || break; sleep 0.5; done
kill -KILL "$PID" 2>/dev/null
wait "$PID" 2>/dev/null
if [ -n "$CAFFEINATE_PID" ]; then
	kill -TERM "$CAFFEINATE_PID" 2>/dev/null || true
	wait "$CAFFEINATE_PID" 2>/dev/null || true
fi
if [ -n "$AUTOTEST_FLAG" ]; then
	rm -f "$AUTOTEST_FLAG"
	AUTOTEST_FLAG=""
fi
cp "$DATA/vita3k.log" "$OUT/vita3k.log" 2>/dev/null

# 7. collect the program's own output and judge
grep -aE "\[($APPNAME|fuelgx)\]" "$OUT/vita3k_stdout.log" | sed -E "s/^.*\[$APPNAME\] //; s/^.*\[fuelgx\] /fuelgx: /" | grep -v '^$' >"$OUT/program.log"
echo "output in $OUT (program.log, vita3k_stdout.log, screenshot.png)"
echo "steps:"; grep -E '^STEP [0-9]' "$OUT/program.log" | sed 's/^/  /'
[ "$APPNAME" = backend_boot ] && { echo "stub summary:"; grep -E '^fuelgx: +(stub|STUB)' "$OUT/program.log" | sed 's/^/  /'; }
if ! grep -q '^start' "$OUT/program.log"; then
	echo "RESULT: program never started"; tail -5 "$OUT/vita3k_stdout.log" >&2; exit 3
fi
if grep -q 'FAIL' "$OUT/program.log"; then
	echo "RESULT: FAIL"; grep 'FAIL' "$OUT/program.log"; exit 1
fi
if [ "$APPNAME" = backend_draw2d ]; then
	echo "host check of the window screenshot (2D scene):"
	python3 -I "$REPO/tools/check_backend_draw2d.py" "$OUT/screenshot.png" | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: screenshot check FAILED"; exit 1; }
elif [ "$APPNAME" = backend_targets ]; then
	echo "host check of the window screenshot (targets, viewport, queue, depth):"
	if grep -q 'RunQueues: ending the open scene' "$OUT/program.log" "$OUT/vita3k_stdout.log" 2>/dev/null; then
		echo "RESULT: mixed frame: a back buffer scene was open while off-screen items were queued"; exit 1
	fi
	python3 -I "$REPO/tools/check_backend_targets.py" "$OUT/screenshot.png" | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: screenshot check FAILED"; exit 1; }
elif [ "$APPNAME" = backend_draw3d ]; then
	echo "host check of the window screenshots (3D scene, one per phase):"
	if grep -q 'RunQueues: ending the open scene' "$OUT/program.log" "$OUT/vita3k_stdout.log" 2>/dev/null; then
		echo "RESULT: mixed frame: a back buffer scene was open while off-screen items were queued"; exit 1
	fi
	python3 -I "$REPO/tools/check_backend_draw3d.py" "$OUT/program.log" "$OUT" | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: 3D screenshot check FAILED"; exit 1; }
elif [ "$APPNAME" = backend_quadpool ]; then
	echo "host check of the window screenshot (quad pool scene):"
	python3 -I "$REPO/tools/check_backend_quadpool.py" "$OUT/screenshot.png" | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: screenshot check FAILED"; exit 1; }
elif [ "$APPNAME" = backend_boot ]; then
	echo "host check of the window screenshots (clear colours):"
	python3 -I "$REPO/tools/check_backend_boot.py" "$OUT/screenshot_phase1.png" green "$OUT/screenshot.png" yellow | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: screenshot colour check FAILED"; exit 1; }
elif [ "$APPNAME" = backend_gameshader ]; then
	echo "host check of the window screenshots (translated game shaders, one per phase):"
	if grep -q 'RunQueues: ending the open scene' "$OUT/program.log" "$OUT/vita3k_stdout.log" 2>/dev/null; then
		echo "RESULT: mixed frame: a back buffer scene was open while off-screen items were queued"; exit 1
	fi
	python3 -I "$REPO/tools/check_backend_gameshader.py" "$OUT/program.log" "$OUT" | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: game shader screenshot check FAILED"; exit 1; }
elif [ "$APPNAME" = backend_engine ]; then
	echo "host check of the window screenshot (engine bitmap, handle resolver, default material/bitmap, font):"
	if grep -q 'RunQueues: ending the open scene' "$OUT/program.log" "$OUT/vita3k_stdout.log" 2>/dev/null; then
		echo "RESULT: mixed frame: a back buffer scene was open while off-screen items were queued"; exit 1
	fi
	python3 -I "$REPO/tools/check_backend_engine.py" "$OUT/program.log" "$OUT/screenshot.png" | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: engine path screenshot check FAILED"; exit 1; }
elif [ "$APPNAME" = fuel_boot ]; then
	echo "host check of the window screenshot (Zouna boot spine dashboard):"
	python3 -I "$REPO/tools/check_fuel_boot.py" "$OUT/program.log" "$OUT/screenshot.png" | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: fuel_boot screenshot check FAILED"; exit 1; }
elif [ "$APPNAME" = fuel_ingame ]; then
	echo "host check of the window screenshots (Menu -> In-Game 3D world, terrain, road, vehicle, HUD):"
	if grep -q 'RunQueues: ending the open scene' "$OUT/program.log" "$OUT/vita3k_stdout.log" 2>/dev/null; then
		echo "RESULT: mixed frame: a back buffer scene was open while off-screen items were queued"; exit 1
	fi
	python3 -I "$REPO/tools/check_fuel_ingame.py" "$OUT/program.log" "$OUT" | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: fuel_ingame screenshot check FAILED"; exit 1; }
elif [ "$APPNAME" = backend_dpc ]; then
	echo "host check of the window screenshot (retail DPC archives, handle resolver, bitmaps, fonts):"
	if grep -q 'RunQueues: ending the open scene' "$OUT/program.log" "$OUT/vita3k_stdout.log" 2>/dev/null; then
		echo "RESULT: mixed frame: a back buffer scene was open while off-screen items were queued"; exit 1
	fi
	python3 -I "$REPO/tools/check_backend_dpc.py" "$OUT/program.log" "$OUT/screenshot.png" | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: retail DPC screenshot check FAILED"; exit 1; }
elif [ "$APPNAME" = backend_dpc3d ]; then
	echo "host check of the window screenshot (retail DPC 3D meshes, materials, bitmaps):"
	if grep -q 'RunQueues: ending the open scene' "$OUT/program.log" "$OUT/vita3k_stdout.log" 2>/dev/null; then
		echo "RESULT: mixed frame: a back buffer scene was open while off-screen items were queued"; exit 1
	fi
	python3 -I "$REPO/tools/check_backend_dpc3d.py" "$OUT/program.log" "$OUT/screenshot.png" | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: retail DPC 3D screenshot check FAILED"; exit 1; }
elif [ "$APPNAME" = backend_uniprobe ]; then
	echo "host check of the window screenshot (vertex uniform operator forms):"
	python3 -I "$REPO/tools/check_backend_uniprobe.py" "$OUT/program.log" "$OUT/screenshot.png" | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: uniform probe check FAILED"; exit 1; }
elif [ "$APPNAME" = backend_texture ]; then
	echo "host check of the window screenshot (texture probes):"
	python3 -I "$REPO/tools/check_backend_texture.py" "$OUT/program.log" "$OUT/screenshot.png" | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: texture probe check FAILED"; exit 1; }
elif [ -f "$OUT/screenshot.png" ]; then
	echo "host check of the window screenshot (step-5 pixels):"
	python3 -I "$REPO/tools/check_screenshot.py" "$OUT/screenshot.png" | tee "$OUT/screenshot_check.txt" | sed 's/^/  /'
	[ "${PIPESTATUS[0]}" = 0 ] || { echo "RESULT: screenshot pixel check FAILED"; exit 1; }
fi
echo "RESULT: no FAIL line ($(wc -l <"$OUT/program.log") program lines)"
exit 0
