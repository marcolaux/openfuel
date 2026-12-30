#!/usr/bin/env bash
# Makes the procedural Free-Ride music on the Mac, without the game or the emulator, about 100 times faster than it plays.
#
#   tools/procedural_music.sh [--drive NAME] [--seconds N] [--seed N] [--out FILE.wav] [--pack FILE] [--play] [--review]
#
#   --drive    tour (default), parked, cruise, sprint, night, storm, restless: the invented drive the music follows
#   --seed     another number is another piece; the same number gives the same piece again
#   --play     play it afterwards
#   --review   measure it against the two songs of the game (tools/procedural_music_review.py)
#
# Next to the WAV there is a .tsv that says when which clip came in. Both hold or come from retail audio and stay outside
# git: by default in ~/Projects/vita3k/runs/procedural-music/renders.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
home="$HOME/Projects/vita3k/runs/procedural-music"
pack="$home/freeride_proc.pack" drive=tour seconds=300 seed=1 out="" play=0 review=0
while [ $# -gt 0 ]; do
    case "$1" in
        --drive) drive="$2"; shift 2 ;;
        --seconds) seconds="$2"; shift 2 ;;
        --seed) seed="$2"; shift 2 ;;
        --out) out="$2"; shift 2 ;;
        --pack) pack="$2"; shift 2 ;;
        --play) play=1; shift ;;
        --review) review=1; shift ;;
        *) sed -n '2,14s/^# \{0,1\}//p' "$0"; exit 2 ;;
    esac
done
[ -n "$out" ] || out="$home/renders/${drive}_${seed}.wav"
mkdir -p "$(dirname "$out")"
if git -C "$(dirname "$out")" rev-parse --is-inside-work-tree >/dev/null 2>&1; then
    echo "refused: $out is inside a git checkout" >&2
    exit 2
fi
[ -f "$pack" ] || python3 "$root/tools/build_procedural_music.py" -o "$pack"

# Compiled again only when a source is newer
bin="$root/build/host-tests/procedural_music_render"
sources=("$root/tools/procedural_music_render.cpp")
for f in procedural_music world_sound game_sound vehicle_sound retail_vehicle_sound sound_bank fuel_audio ingame_hud_menu \
    port_words profile_stats pilot_vehicle_stream car_occlusion vehicle_specs vehicle_drawn retail_vehicle_dynamics \
    world_streaming world_particles world_skin world_animation world_scene ingame_vehicle vehicle_loose vehicle_damage \
    vehicle_rig pilot_pose pilot_motion retail_camera dpc_mesh bitmap_adapt renderer_z_base vita_platform; do
    sources+=("$root/src/$f.cpp")
done
if [ ! -x "$bin" ] || [ -n "$(find "${sources[@]}" "$root/include/fuelgx" -newer "$bin" -print -quit)" ]; then
    mkdir -p "$(dirname "$bin")"
    "$root/tools/host_cxx.sh" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
        "${sources[@]}" -o "$bin"
fi
"$bin" --pack "$pack" --out "$out" --log "${out%.wav}.tsv" --drive "$drive" --seconds "$seconds" --seed "$seed"
[ "$review" = 0 ] || python3 "$root/tools/procedural_music_review.py" "$out"
[ "$play" = 0 ] || afplay "$out"
