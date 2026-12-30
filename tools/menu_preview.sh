#!/usr/bin/env bash
# Builds tools/menu_preview.cpp when needed and runs it. The build goes to $MENU_PREVIEW_BUILD (default build-menu-preview).
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
out="${MENU_PREVIEW_BUILD:-$root/build-menu-preview}"
mkdir -p "$out"
flags=(-std=c++17 -O2 -Wall -Wextra -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src")
link=0
pids=()
objects=()
for f in menu_script menu_options menu_profile menu_profile_data menu_screens menu_map menu_map_data menu_map_page menu_editor menu_editor_data menu_editor_page menu_editor_roads gps_route gps_route_roads race_results race_display menu_game_data ingame_hud_menu profile_stats vehicle_specs race_rtc retail_vehicle_dynamics vehicle_drawn ingame_vehicle vehicle_rig retail_camera world_streaming \
         world_particles world_skin world_animation pilot_pose world_scene world_terrain retail_ground retail_ground_field retail_ground_mesh \
         retail_ground_noise retail_ground_roads retail_ground_surface retail_race_route dpc_mesh dpc_loader bitmap_adapt renderer_z_base vita_platform \
         controls language port_words; do
    o="$out/$f.o"
    objects+=("$o")
    if [[ ! -f "$o" || -n "$(find "$root/src/$f.cpp" "$root/include" -newer "$o" -print -quit)" ]]; then
        clang++ "${flags[@]}" -c "$root/src/$f.cpp" -o "$o" &
        pids+=($!)
        link=1
    fi
done
for p in ${pids[@]+"${pids[@]}"}; do wait "$p"; done
if [[ $link == 1 || ! -x "$out/menu_preview" || "$root/tools/menu_preview.cpp" -nt "$out/menu_preview" ]]; then
    clang++ "${flags[@]}" "$root/tools/menu_preview.cpp" "${objects[@]}" -o "$out/menu_preview"
fi
exec "$out/menu_preview" "$@"
