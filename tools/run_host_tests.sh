#!/usr/bin/env bash
# Build and run the host tests (portable code only, no Vita SDK). Needs clang++ (macOS: Xcode command line tools) or g++.
#   tools/run_host_tests.sh
set -eu
root="$(cd "$(dirname "$0")/.." && pwd)"
out="$root/build/host-tests" # one per checkout: a shared folder let parallel runs overwrite each other
mkdir -p "$out"
cxx="$root/tools/host_cxx.sh" # leaves out what is up to date; the tests themselves always run
ground=("$root/src/retail_ground.cpp" "$root/src/retail_ground_field.cpp" "$root/src/retail_ground_mesh.cpp"
        "$root/src/retail_ground_noise.cpp"
        "$root/src/retail_ground_roads.cpp" "$root/src/retail_ground_surface.cpp" "$root/src/retail_race_route.cpp")
"$cxx" -std=c++17 -Wall -Wextra -O1 -g -I"$root/include" -I"$root/src" \
    "$root/tests/uniform_layout_test.cpp" "$root/src/uniform_layout.cpp" -o "$out/uniform_layout_test"
"$cxx" -std=c++17 -Wall -Wextra -O1 -g -I"$root/include" -I"$root/src" \
    "$root/tests/postfx_kernel_test.cpp" "$root/src/uniform_layout.cpp" -o "$out/postfx_kernel_test"
"$cxx" -std=c++17 -Wall -Wextra -O1 -g -I"$root/include" -I"$root/src" \
    "$root/tests/bitmap_adapt_test.cpp" "$root/src/bitmap_adapt.cpp" -o "$out/bitmap_adapt_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/renderer_z_base_test.cpp" "$root/src/renderer_z_base.cpp" -o "$out/renderer_z_base_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/camera_scatter_test.cpp" "$root/src/camera_scatter.cpp" "$root/src/uniform_layout.cpp" \
    -o "$out/camera_scatter_test"
"$cxx" -std=c++17 -Wall -Wextra -O1 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/dpc_parse_test.cpp" "$root/src/dpc_loader.cpp" "$root/src/bitmap_adapt.cpp" -o "$out/dpc_parse_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/dpc_mesh_test.cpp" "$root/src/dpc_mesh.cpp" -o "$out/dpc_mesh_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -I"$root/include" -I"$root/src" \
    "$root/tests/rebase_indices_test.cpp" -o "$out/rebase_indices_test"
"$out/rebase_indices_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -I"$root/include" -I"$root/src" \
    "$root/tests/queue_sort_test.cpp" -o "$out/queue_sort_test"
"$out/queue_sort_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -I"$root/include" -I"$root/src" \
    "$root/tests/frame_workers_test.cpp" "$root/src/frame_workers.cpp" -lpthread -o "$out/frame_workers_test"
"$out/frame_workers_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -I"$root/include" \
    "$root/tests/menu_still_test.cpp" -o "$out/menu_still_test"
"$out/menu_still_test"
"$out/bitmap_adapt_test"
"$out/uniform_layout_test"
"$out/postfx_kernel_test"
"$out/renderer_z_base_test"
"$out/camera_scatter_test"
"$out/dpc_parse_test"
"$out/dpc_mesh_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/tsc_console_test.cpp" "$root/src/vita_platform.cpp" "$root/src/tsc_console.cpp" -o "$out/tsc_console_test"
"$out/tsc_console_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/world_lod_test.cpp" -o "$out/world_lod_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/tunable_test.cpp" -o "$out/tunable_test"
"$out/tunable_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g "$root/tests/arena_watch_test.cpp" -o "$out/arena_watch_test"
"$out/arena_watch_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/used_shaders_test.cpp" -o "$out/used_shaders_test"
"$out/used_shaders_test"
"$cxx" -std=c++17 -Wall -Wextra -O1 -g -I"$root/include" "$root/tests/jump_parts_test.cpp" -o "$out/jump_parts_test"
"$out/jump_parts_test"
"$cxx" -std=c++17 -Wall -Wextra -O1 -g -I"$root/include" -I"$root/src" \
    "$root/tests/race_vehicle_test.cpp" "$root/src/ingame_hud_menu.cpp" "$root/src/port_words.cpp" "$root/src/menu_editor_data.cpp" \
    "$root/src/profile_stats.cpp" "$root/src/vita_platform.cpp" -o "$out/race_vehicle_test"
"$out/race_vehicle_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/late_reads_test.cpp" -lpthread -o "$out/late_reads_test"
"$out/late_reads_test"
"$cxx" -std=c++17 -Wall -Wextra -O1 -g -I"$root/include" "$root/tests/read_blocks_test.cpp" -o "$out/read_blocks_test"
"$out/read_blocks_test"
"$cxx" -std=c++17 -Wall -Wextra -O1 -g -I"$root/include" "$root/tests/card_first_test.cpp" "$root/src/load_turn.cpp" -lpthread -o "$out/card_first_test"
"$out/card_first_test"
"$out/world_lod_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/world_search_test.cpp" -o "$out/world_search_test"
"$out/world_search_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/fast_minmax_test.cpp" -o "$out/fast_minmax_test"
"$out/fast_minmax_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/tile_ring_test.cpp" -o "$out/tile_ring_test"
"$out/tile_ring_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/key_table_test.cpp" -o "$out/key_table_test"
"$out/key_table_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/batch_ring_test.cpp" -o "$out/batch_ring_test"
"$out/batch_ring_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/draw_memo_test.cpp" -o "$out/draw_memo_test"
"$out/draw_memo_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/picture_exposure_test.cpp" -o "$out/picture_exposure_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/horizon_glow_test.cpp" -o "$out/horizon_glow_test"
"$out/horizon_glow_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" "$root/tests/ground_gloss_test.cpp" -o "$out/ground_gloss_test"
"$out/ground_gloss_test"
"$out/picture_exposure_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/occlusion_test.cpp" -o "$out/occlusion_test"
"$out/occlusion_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/tests" \
    "$root/tests/picture_time_test.cpp" -o "$out/picture_time_test"
"$out/picture_time_test"
"$cxx" -std=c++17 -Wall -Wextra -O1 -g -I"$root/include" "$root/tests/flip_test.cpp" -o "$out/flip_test"
"$out/flip_test"
"$cxx" -std=c++17 -Wall -Wextra -O1 -g -I"$root/include" "$root/tests/upload_pieces_test.cpp" -o "$out/upload_pieces_test"
"$out/upload_pieces_test"
"$cxx" -std=c++17 -Wall -Wextra -O1 -g -I"$root/src" "$root/tests/vertex_registers_test.cpp" -o "$out/vertex_registers_test"
"$out/vertex_registers_test" "$root"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/coarse_mesh_test.cpp" -o "$out/coarse_mesh_test"
"$out/coarse_mesh_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/mesh_order_test.cpp" -o "$out/mesh_order_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/mesh_pieces_test.cpp" -o "$out/mesh_pieces_test"
"$out/mesh_pieces_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/object_haze_test.cpp" "$root/src/object_haze.cpp" "$root/src/retail_light.cpp" -o "$out/object_haze_test"
"$out/object_haze_test"
"$out/mesh_order_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/sky_patches_test.cpp" -o "$out/sky_patches_test"
"$out/sky_patches_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/world_scene_test.cpp" "$root/src/world_scene.cpp" "$root/src/retail_decals.cpp" \
    "$root/src/dpc_mesh.cpp" -o "$out/world_scene_test"
"$out/world_scene_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/world_particles_test.cpp" "$root/src/world_particles.cpp" "$root/src/world_scene.cpp" "$root/src/retail_decals.cpp" \
    "$root/src/dpc_mesh.cpp" -o "$out/world_particles_test"
"$out/world_particles_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/world_skin_test.cpp" "$root/src/world_skin.cpp" "$root/src/world_animation.cpp" "$root/src/pilot_pose.cpp" "$root/src/pilot_motion.cpp" "$root/src/dpc_mesh.cpp" \
    -o "$out/world_skin_test"
"$out/world_skin_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/retail_ground_test.cpp" "${ground[@]}" "$root/src/world_terrain.cpp" "$root/src/dpc_mesh.cpp" \
    -o "$out/retail_ground_test"
"$out/retail_ground_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/hill_pieces_test.cpp" "${ground[@]}" "$root/src/world_terrain.cpp" "$root/src/dpc_mesh.cpp" \
    -lpthread -o "$out/hill_pieces_test"
"$out/hill_pieces_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/lake_bed_test.cpp" "$root/src/retail_water.cpp" "${ground[@]}" "$root/src/world_terrain.cpp" "$root/src/dpc_mesh.cpp" \
    -lpthread -o "$out/lake_bed_test"
"$out/lake_bed_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/world_terrain_test.cpp" "$root/src/world_terrain.cpp" "${ground[@]}" "$root/src/dpc_mesh.cpp" -o "$out/world_terrain_test"
"$out/world_terrain_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/hud_minimap_test.cpp" "${ground[@]}" "$root/src/world_terrain.cpp" "$root/src/dpc_mesh.cpp" \
    "$root/src/ingame_hud_menu.cpp" "$root/src/port_words.cpp" "$root/src/menu_editor_data.cpp" "$root/src/profile_stats.cpp" "$root/src/vita_platform.cpp" \
    -o "$out/hud_minimap_test"
"$out/hud_minimap_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/retail_water_test.cpp" "$root/src/retail_water.cpp" "${ground[@]}" \
    "$root/src/world_terrain.cpp" "$root/src/dpc_mesh.cpp" -o "$out/retail_water_test"
"$out/retail_water_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/world_axes_test.cpp" "$root/src/vehicle_specs.cpp" "$root/src/vehicle_drawn.cpp" "$root/src/retail_vehicle_dynamics.cpp" \
    "$root/src/ingame_vehicle.cpp" "$root/src/vehicle_loose.cpp" "$root/src/vehicle_damage.cpp" "$root/src/vehicle_rig.cpp" "$root/src/pilot_pose.cpp" "$root/src/pilot_motion.cpp" "$root/src/retail_camera.cpp" "$root/src/ingame_hud_menu.cpp" "$root/src/port_words.cpp" "$root/src/profile_stats.cpp" \
    "$root/src/dpc_mesh.cpp" "$root/src/renderer_z_base.cpp" "$root/src/vita_platform.cpp" -o "$out/world_axes_test"
"$out/world_axes_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/ingame_vehicle_test.cpp" "$root/src/vehicle_specs.cpp" "$root/src/vehicle_drawn.cpp" "$root/src/retail_vehicle_dynamics.cpp" \
    "$root/src/ingame_vehicle.cpp" "$root/src/vehicle_loose.cpp" "$root/src/vehicle_damage.cpp" "$root/src/vehicle_rig.cpp" "$root/src/pilot_pose.cpp" "$root/src/pilot_motion.cpp" "$root/src/retail_camera.cpp" "$root/src/dpc_mesh.cpp" \
    "$root/src/renderer_z_base.cpp" "$root/src/vita_platform.cpp" -o "$out/ingame_vehicle_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/vehicle_effects_test.cpp" "$root/src/vehicle_effects.cpp" -o "$out/vehicle_effects_test"
"$out/vehicle_effects_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/vehicle_sparks_test.cpp" "$root/src/vehicle_sparks.cpp" -o "$out/vehicle_sparks_test"
"$out/vehicle_sparks_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/vehicle_patches_test.cpp" "$root/src/vehicle_patches.cpp" -o "$out/vehicle_patches_test"
"$out/vehicle_patches_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/vehicle_damage_test.cpp" "$root/src/vehicle_damage.cpp" -o "$out/vehicle_damage_test"
"$out/vehicle_damage_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/vehicle_loose_test.cpp" "$root/src/vehicle_loose.cpp" "$root/src/vehicle_damage.cpp" "$root/src/dpc_mesh.cpp" \
    -o "$out/vehicle_loose_test"
"$out/vehicle_loose_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/pilot_fall_test.cpp" "$root/src/pilot_fall.cpp" "$root/src/pilot_pose.cpp" "$root/src/vehicle_rig.cpp" "$root/src/dpc_mesh.cpp" \
    -o "$out/pilot_fall_test"
"$out/pilot_fall_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/livery_wreck_test.cpp" "$root/src/livery_wreck.cpp" "$root/src/ingame_vehicle.cpp" "$root/src/vehicle_loose.cpp" "$root/src/vehicle_damage.cpp" "$root/src/vehicle_rig.cpp" "$root/src/pilot_pose.cpp" "$root/src/pilot_motion.cpp" "$root/src/retail_camera.cpp" "$root/src/dpc_mesh.cpp" "$root/src/renderer_z_base.cpp" \
    -o "$out/livery_wreck_test"
"$out/livery_wreck_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/screen_effects_test.cpp" "$root/src/screen_effects.cpp" -o "$out/screen_effects_test"
"$out/screen_effects_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/snow_tank_test.cpp" "$root/src/snow_tank.cpp" -o "$out/snow_tank_test"
"$out/snow_tank_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/rain_tank_test.cpp" "$root/src/rain_tank.cpp" -o "$out/rain_tank_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/wind_tank_test.cpp" "$root/src/wind_tank.cpp" -o "$out/wind_tank_test"
"$out/rain_tank_test"
"$out/wind_tank_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/lightning_test.cpp" "$root/src/lightning.cpp" -o "$out/lightning_test"
"$out/lightning_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/tornado_test.cpp" "$root/src/tornado.cpp" "$root/src/retail_vehicle_dynamics.cpp" -o "$out/tornado_test"
"$out/tornado_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/world_flyby_test.cpp" "$root/src/world_flyby.cpp" -o "$out/world_flyby_test"
"$out/world_flyby_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/vehicle_debris_test.cpp" "$root/src/vehicle_debris.cpp" "$root/src/dpc_mesh.cpp" \
    -o "$out/vehicle_debris_test"
"$out/vehicle_debris_test"
"$out/ingame_vehicle_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/ingame_loop_test.cpp" "$root/src/vehicle_specs.cpp" "$root/src/vehicle_drawn.cpp" "$root/src/retail_vehicle_dynamics.cpp" \
    "$root/src/world_scene.cpp" "$root/src/world_terrain.cpp" "${ground[@]}" \
    "$root/src/ingame_vehicle.cpp" "$root/src/vehicle_loose.cpp" "$root/src/vehicle_damage.cpp" "$root/src/vehicle_rig.cpp" "$root/src/pilot_pose.cpp" "$root/src/pilot_motion.cpp" "$root/src/retail_camera.cpp" "$root/src/dpc_mesh.cpp" "$root/src/renderer_z_base.cpp" \
    "$root/src/vita_platform.cpp" "$root/src/tsc_console.cpp" -o "$out/ingame_loop_test"
"$out/ingame_loop_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/world_streaming_test.cpp" "$root/src/world_streaming.cpp" "$root/src/vita_platform.cpp" "$root/src/world_particles.cpp" "$root/src/world_skin.cpp" "$root/src/world_animation.cpp" "$root/src/pilot_pose.cpp" "$root/src/pilot_motion.cpp" "$root/src/world_scene.cpp" \
    "$root/src/world_terrain.cpp" "${ground[@]}" "$root/src/dpc_mesh.cpp" "$root/src/dpc_loader.cpp" \
    "$root/src/bitmap_adapt.cpp" -o "$out/world_streaming_test"
"$out/world_streaming_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/race_rtc_test.cpp" "$root/src/vehicle_specs.cpp" "$root/src/vehicle_drawn.cpp" "$root/src/retail_vehicle_dynamics.cpp" \
    "$root/src/race_rtc.cpp" "$root/src/race_flight.cpp" "$root/src/world_skin.cpp" "$root/src/world_animation.cpp" "$root/src/dpc_loader.cpp" "$root/src/bitmap_adapt.cpp" "$root/src/world_scene.cpp" \
    "$root/src/world_terrain.cpp" "${ground[@]}" "$root/src/ingame_vehicle.cpp" "$root/src/vehicle_loose.cpp" "$root/src/vehicle_damage.cpp" "$root/src/vehicle_rig.cpp" "$root/src/pilot_pose.cpp" "$root/src/pilot_motion.cpp" "$root/src/retail_camera.cpp" "$root/src/dpc_mesh.cpp" \
    "$root/src/renderer_z_base.cpp" "$root/src/vita_platform.cpp" -o "$out/race_rtc_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/zone_notice_test.cpp" "$root/src/zone_notice.cpp" \
    "$root/src/race_rtc.cpp" "$root/src/ingame_hud_menu.cpp" "$root/src/port_words.cpp" "$root/src/profile_stats.cpp" "$root/src/ingame_vehicle.cpp" "$root/src/vehicle_loose.cpp" "$root/src/vehicle_damage.cpp" "$root/src/vehicle_rig.cpp" \
    "$root/src/retail_camera.cpp" "$root/src/pilot_pose.cpp" "$root/src/pilot_motion.cpp" "$root/src/renderer_z_base.cpp" "$root/src/vita_platform.cpp" \
    "$root/src/world_streaming.cpp" "$root/src/world_particles.cpp" "$root/src/world_skin.cpp" "$root/src/world_animation.cpp" \
    "$root/src/world_scene.cpp" "$root/src/world_terrain.cpp" "${ground[@]}" "$root/src/dpc_mesh.cpp" \
    "$root/src/dpc_loader.cpp" "$root/src/bitmap_adapt.cpp" -o "$out/zone_notice_test"
"$out/zone_notice_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" \
    "$root/tests/film_rules_test.cpp" -o "$out/film_rules_test"
"$out/film_rules_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/start_check_test.cpp" "$root/src/start_check.cpp" -o "$out/start_check_test"
"$out/start_check_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/race_signs_test.cpp" "$root/src/race_signs.cpp" "$root/src/vista_signs.cpp" \
    -o "$out/race_signs_test"
"$out/race_signs_test"
"$out/race_rtc_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/fuel_audio_test.cpp" "$root/src/fuel_audio.cpp" "$root/src/dpc_mesh.cpp" -o "$out/fuel_audio_test"
"$out/fuel_audio_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/weather_daylight_test.cpp" "$root/src/weather_daylight.cpp" "$root/src/race_weather.cpp" "$root/src/retail_light.cpp" \
    -o "$out/weather_daylight_test"
"$out/weather_daylight_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/race_weather_test.cpp" "$root/src/race_weather.cpp" "$root/src/weather_daylight.cpp" "$root/src/retail_light.cpp" \
    "$root/src/ingame_hud_menu.cpp" "$root/src/port_words.cpp" "$root/src/menu_editor_data.cpp" "$root/src/profile_stats.cpp" "$root/src/vita_platform.cpp" \
    -o "$out/race_weather_test"
"$out/race_weather_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/retail_light_test.cpp" "$root/src/retail_light.cpp" -o "$out/retail_light_test"
"$out/retail_light_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/retail_sky_cube_test.cpp" "$root/src/retail_sky_cube.cpp" "$root/src/retail_light.cpp" \
    -o "$out/retail_sky_cube_test"
"$out/retail_sky_cube_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/retail_shadow_test.cpp" "$root/src/retail_shadow.cpp" -o "$out/retail_shadow_test"
"$out/retail_shadow_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/ingame_hud_menu_test.cpp" "$root/src/ingame_hud_menu.cpp" "$root/src/port_words.cpp" "$root/src/menu_editor_data.cpp" "$root/src/profile_stats.cpp" "$root/src/vita_platform.cpp" \
    -o "$out/ingame_hud_menu_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/tutorials_test.cpp" "$root/src/tutorials.cpp" "$root/src/ingame_hud_menu.cpp" "$root/src/port_words.cpp" "$root/src/menu_editor_data.cpp" "$root/src/profile_stats.cpp" "$root/src/vita_platform.cpp" \
    -o "$out/tutorials_test"
"$out/tutorials_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/profile_save_test.cpp" "$root/src/ingame_hud_menu.cpp" "$root/src/port_words.cpp" "$root/src/menu_editor_data.cpp" "$root/src/profile_stats.cpp" "$root/src/vita_platform.cpp" \
    -o "$out/profile_save_test"
"$out/profile_save_test"
"$out/ingame_hud_menu_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -I"$root/include" -I"$root/src" \
    "$root/tests/load_turn_test.cpp" "$root/src/load_turn.cpp" "$root/src/ingame_hud_menu.cpp" "$root/src/port_words.cpp" "$root/src/profile_stats.cpp" "$root/src/vita_platform.cpp" \
    -lpthread -o "$out/load_turn_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/compass_marks_test.cpp" "$root/src/compass_marks.cpp" "$root/src/ingame_hud_menu.cpp" "$root/src/port_words.cpp" "$root/src/menu_editor_data.cpp" "$root/src/profile_stats.cpp" "$root/src/vita_platform.cpp" \
    -o "$out/compass_marks_test"
"$out/compass_marks_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -I"$root/include" -I"$root/src" \
    "$root/tests/find_notices_test.cpp" "$root/src/find_notices.cpp" "$root/src/menu_script.cpp" -o "$out/find_notices_test"
"$out/find_notices_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -I"$root/include" "$root/tests/gps_route_test.cpp" "$root/src/gps_route.cpp" \
    -o "$out/gps_route_test"
"$out/gps_route_test"
"$out/load_turn_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/menu_test.cpp" "$root/src/menu_script.cpp" "$root/src/menu_options.cpp" "$root/src/controls.cpp" "$root/src/language.cpp" "$root/src/menu_profile.cpp" "$root/src/menu_profile_data.cpp" "$root/src/menu_screens.cpp" "$root/src/race_results.cpp" "$root/src/menu_map.cpp" "$root/src/menu_map_data.cpp" "$root/src/menu_map_page.cpp" "$root/src/menu_editor.cpp" "$root/src/gps_route.cpp" "$root/src/menu_editor_page.cpp" "$root/src/menu_game_data.cpp" "$root/src/menu_stage.cpp" "$root/src/race_display.cpp" \
    "$root/src/ingame_hud_menu.cpp" "$root/src/port_words.cpp" "$root/src/profile_stats.cpp" "$root/src/vehicle_specs.cpp" "$root/src/vehicle_drawn.cpp" "$root/src/retail_vehicle_dynamics.cpp" "$root/src/ingame_vehicle.cpp" "$root/src/vehicle_loose.cpp" "$root/src/vehicle_damage.cpp" \
    "$root/src/vehicle_rig.cpp" "$root/src/pilot_pose.cpp" "$root/src/retail_camera.cpp" "$root/src/dpc_mesh.cpp" "$root/src/renderer_z_base.cpp" \
    "$root/src/vita_platform.cpp" -o "$out/menu_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -I"$root/include" -I"$root/src" \
    "$root/tests/language_test.cpp" "$root/src/language.cpp" "$root/src/port_words.cpp" "$root/src/menu_script.cpp" -o "$out/language_test"
"$out/language_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/controls_test.cpp" "$root/src/controls.cpp" "$root/src/port_words.cpp" "$root/src/ingame_vehicle.cpp" "$root/src/vehicle_loose.cpp" "$root/src/vehicle_damage.cpp" "$root/src/vehicle_specs.cpp" \
    "$root/src/vehicle_drawn.cpp" "$root/src/retail_vehicle_dynamics.cpp" "$root/src/vehicle_rig.cpp" "$root/src/pilot_pose.cpp" \
    "$root/src/retail_camera.cpp" "$root/src/dpc_mesh.cpp" "$root/src/renderer_z_base.cpp" "$root/src/vita_platform.cpp" -o "$out/controls_test"
"$out/controls_test"
"$out/menu_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/retail_vehicle_dynamics_test.cpp" "$root/src/retail_vehicle_dynamics.cpp" \
    -o "$out/retail_vehicle_dynamics_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/retail_ai_driver_test.cpp" -o "$out/retail_ai_driver_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" -I"$root/tests" \
    "$root/tests/retail_loose_object_test.cpp" "$root/src/retail_vehicle_dynamics.cpp" \
    -o "$out/retail_loose_object_test"
"$out/retail_loose_object_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" -I"$root/tests" \
    "$root/tests/loose_objects_test.cpp" "$root/src/loose_objects.cpp" "$root/src/tornado.cpp" "$root/src/physic_collision.cpp" \
    "$root/src/vehicle_specs.cpp" "$root/src/vehicle_drawn.cpp" "$root/src/retail_vehicle_dynamics.cpp" "$root/src/world_streaming.cpp" \
    "$root/src/world_particles.cpp" "$root/src/world_skin.cpp" "$root/src/world_animation.cpp" "$root/src/world_scene.cpp" "$root/src/world_terrain.cpp" \
    "${ground[@]}" "$root/src/ingame_vehicle.cpp" "$root/src/vehicle_loose.cpp" "$root/src/vehicle_damage.cpp" "$root/src/vehicle_rig.cpp" "$root/src/pilot_pose.cpp" \
    "$root/src/retail_camera.cpp" "$root/src/dpc_mesh.cpp" "$root/src/dpc_loader.cpp" "$root/src/bitmap_adapt.cpp" \
    "$root/src/renderer_z_base.cpp" "$root/src/vita_platform.cpp" -o "$out/loose_objects_test"
"$out/loose_objects_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/falling_scenery_test.cpp" "$root/src/falling_scenery.cpp" "$root/src/physic_collision.cpp" "$root/src/race_rtc.cpp" \
    "$root/src/race_flight.cpp" "$root/src/vehicle_specs.cpp" "$root/src/vehicle_drawn.cpp" "$root/src/retail_vehicle_dynamics.cpp" \
    "$root/src/world_streaming.cpp" "$root/src/world_particles.cpp" "$root/src/world_skin.cpp" "$root/src/world_animation.cpp" \
    "$root/src/world_scene.cpp" "$root/src/world_terrain.cpp" "${ground[@]}" "$root/src/ingame_vehicle.cpp" "$root/src/vehicle_loose.cpp" "$root/src/vehicle_damage.cpp" "$root/src/vehicle_rig.cpp" \
    "$root/src/pilot_pose.cpp" "$root/src/pilot_motion.cpp" "$root/src/retail_camera.cpp" "$root/src/dpc_mesh.cpp" "$root/src/dpc_loader.cpp" \
    "$root/src/bitmap_adapt.cpp" "$root/src/renderer_z_base.cpp" "$root/src/vita_platform.cpp" -o "$out/falling_scenery_test"
"$out/falling_scenery_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/race_cost_test.cpp" "$root/src/loose_objects.cpp" "$root/src/tornado.cpp" "$root/src/physic_collision.cpp" \
    "$root/src/vehicle_specs.cpp" "$root/src/vehicle_drawn.cpp" "$root/src/retail_vehicle_dynamics.cpp" "$root/src/world_streaming.cpp" \
    "$root/src/retail_ai_driver.cpp" "$root/src/ai_traffic.cpp" "$root/src/retail_traffic.cpp" "$root/src/race_rtc.cpp" \
    "$root/src/gps_route.cpp" "$root/src/gps_route_roads.cpp" \
    "$root/src/retail_automesh.cpp" "$root/src/retail_props.cpp" "$root/src/retail_vegetation.cpp" "$root/src/retail_vegetation_clearings.cpp" \
    "$root/src/ingame_hud_menu.cpp" "$root/src/port_words.cpp" "$root/src/profile_stats.cpp" "$root/src/menu_editor_data.cpp" \
    "$root/src/pilot_vehicle_stream.cpp" "$root/src/car_occlusion.cpp" \
    "$root/src/world_particles.cpp" "$root/src/world_skin.cpp" "$root/src/world_animation.cpp" "$root/src/world_scene.cpp" "$root/src/world_terrain.cpp" \
    "${ground[@]}" "$root/src/ingame_vehicle.cpp" "$root/src/vehicle_loose.cpp" "$root/src/vehicle_damage.cpp" "$root/src/vehicle_rig.cpp" "$root/src/pilot_pose.cpp" "$root/src/pilot_motion.cpp" \
    "$root/src/retail_camera.cpp" "$root/src/dpc_mesh.cpp" "$root/src/dpc_loader.cpp" "$root/src/bitmap_adapt.cpp" \
    "$root/src/renderer_z_base.cpp" "$root/src/vita_platform.cpp" -o "$out/race_cost_test"
"$out/race_cost_test"

"$cxx" -std=c++17 -Wall -Wextra -O1 -g -I"$root/include" -I"$root/src" \
    "$root/tests/retail_race_route_test.cpp" "$root/src/retail_race_route.cpp" "$root/src/retail_ground_roads.cpp" \
    -o "$out/retail_race_route_test"
"$out/retail_race_route_test"
"$out/retail_ai_driver_test"
"$out/retail_vehicle_dynamics_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/retail_camera_test.cpp" "$root/src/retail_camera.cpp" -o "$out/retail_camera_test"
"$out/retail_camera_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/vehicle_specs_test.cpp" "$root/src/vehicle_specs.cpp" "$root/src/vehicle_drawn.cpp" "$root/src/retail_vehicle_dynamics.cpp" "$root/src/ingame_vehicle.cpp" "$root/src/vehicle_loose.cpp" "$root/src/vehicle_damage.cpp" "$root/src/vehicle_rig.cpp" "$root/src/pilot_pose.cpp" "$root/src/pilot_motion.cpp" "$root/src/retail_camera.cpp" \
    "$root/src/dpc_mesh.cpp" "$root/src/renderer_z_base.cpp" "$root/src/vita_platform.cpp" \
    -o "$out/vehicle_specs_test"
"$out/vehicle_specs_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/ai_traffic_test.cpp" "$root/src/vehicle_specs.cpp" "$root/src/vehicle_drawn.cpp" "$root/src/retail_vehicle_dynamics.cpp" \
    "$root/src/retail_ai_driver.cpp" "$root/src/ai_traffic.cpp" "$root/src/retail_traffic.cpp" "$root/src/race_rtc.cpp" "$root/src/gps_route.cpp" "$root/src/gps_route_roads.cpp" \
    "$root/src/world_scene.cpp" "$root/src/world_terrain.cpp" "${ground[@]}" "$root/src/ingame_vehicle.cpp" "$root/src/vehicle_loose.cpp" "$root/src/vehicle_damage.cpp" "$root/src/vehicle_rig.cpp" "$root/src/pilot_pose.cpp" "$root/src/pilot_motion.cpp" "$root/src/retail_camera.cpp" \
    "$root/src/dpc_mesh.cpp" "$root/src/renderer_z_base.cpp" "$root/src/vita_platform.cpp" \
    -o "$out/ai_traffic_test"
"$out/ai_traffic_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/challenge_rules_test.cpp" "$root/src/race_weather.cpp" "$root/src/tornado.cpp" "$root/src/vehicle_specs.cpp" "$root/src/vehicle_drawn.cpp" "$root/src/retail_vehicle_dynamics.cpp" \
    "$root/src/retail_ai_driver.cpp" "$root/src/ai_traffic.cpp" "$root/src/retail_traffic.cpp" "$root/src/race_rtc.cpp" \
    "$root/src/ingame_hud_menu.cpp" "$root/src/port_words.cpp" "$root/src/menu_editor_data.cpp" "$root/src/profile_stats.cpp" \
    "$root/src/world_scene.cpp" "$root/src/world_terrain.cpp" "${ground[@]}" "$root/src/ingame_vehicle.cpp" "$root/src/vehicle_loose.cpp" "$root/src/vehicle_damage.cpp" "$root/src/vehicle_rig.cpp" "$root/src/pilot_pose.cpp" "$root/src/pilot_motion.cpp" "$root/src/retail_camera.cpp" \
    "$root/src/dpc_mesh.cpp" "$root/src/renderer_z_base.cpp" "$root/src/vita_platform.cpp" \
    -o "$out/challenge_rules_test"
"$out/challenge_rules_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/physic_collision_test.cpp" "$root/src/physic_collision.cpp" "$root/src/world_streaming.cpp" \
    "$root/src/world_particles.cpp" "$root/src/world_skin.cpp" "$root/src/world_animation.cpp" "$root/src/world_scene.cpp" "$root/src/world_terrain.cpp" "${ground[@]}" "$root/src/ingame_vehicle.cpp" "$root/src/vehicle_loose.cpp" "$root/src/vehicle_damage.cpp" "$root/src/vehicle_rig.cpp" "$root/src/pilot_pose.cpp" "$root/src/pilot_motion.cpp" "$root/src/retail_camera.cpp" \
    "$root/src/fuel_audio.cpp" "$root/src/dpc_mesh.cpp" "$root/src/dpc_loader.cpp" \
    "$root/src/bitmap_adapt.cpp" "$root/src/renderer_z_base.cpp" "$root/src/vita_platform.cpp" \
    -o "$out/physic_collision_test"
"$out/physic_collision_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/retail_vehicle_sound_test.cpp" "$root/src/retail_vehicle_sound.cpp" -o "$out/retail_vehicle_sound_test"
"$out/retail_vehicle_sound_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/retail_vegetation_test.cpp" "$root/src/retail_vegetation.cpp" "$root/src/retail_vegetation_clearings.cpp" \
    "$root/src/race_rtc.cpp" "$root/src/ingame_hud_menu.cpp" "$root/src/port_words.cpp" "$root/src/profile_stats.cpp" "$root/src/ingame_vehicle.cpp" "$root/src/vehicle_loose.cpp" "$root/src/vehicle_damage.cpp" "$root/src/vehicle_rig.cpp" \
    "$root/src/retail_camera.cpp" "$root/src/pilot_pose.cpp" "$root/src/pilot_motion.cpp" "$root/src/renderer_z_base.cpp" "$root/src/vita_platform.cpp" \
    "$root/src/world_streaming.cpp" "$root/src/world_particles.cpp" "$root/src/world_skin.cpp" "$root/src/world_animation.cpp" \
    "$root/src/world_scene.cpp" "$root/src/world_terrain.cpp" "${ground[@]}" "$root/src/dpc_mesh.cpp" \
    "$root/src/dpc_loader.cpp" "$root/src/bitmap_adapt.cpp" -o "$out/retail_vegetation_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/retail_automesh_test.cpp" "$root/src/retail_automesh.cpp" "$root/src/retail_props.cpp" \
    "$root/src/retail_vegetation.cpp" "$root/src/retail_vegetation_clearings.cpp" \
    "$root/src/race_rtc.cpp" "$root/src/ingame_hud_menu.cpp" "$root/src/port_words.cpp" "$root/src/profile_stats.cpp" "$root/src/ingame_vehicle.cpp" "$root/src/vehicle_loose.cpp" "$root/src/vehicle_damage.cpp" "$root/src/vehicle_rig.cpp" \
    "$root/src/retail_camera.cpp" "$root/src/pilot_pose.cpp" "$root/src/renderer_z_base.cpp" "$root/src/vita_platform.cpp" \
    "$root/src/world_streaming.cpp" "$root/src/world_particles.cpp" "$root/src/world_skin.cpp" "$root/src/world_animation.cpp" \
    "$root/src/world_scene.cpp" "$root/src/world_terrain.cpp" "${ground[@]}" "$root/src/dpc_mesh.cpp" \
    "$root/src/dpc_loader.cpp" "$root/src/bitmap_adapt.cpp" -o "$out/retail_automesh_test"
"$out/retail_vegetation_test"
"$out/retail_automesh_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/pilot_vehicle_stream_test.cpp" "$root/src/pilot_vehicle_stream.cpp" "$root/src/car_occlusion.cpp" \
    "$root/src/world_streaming.cpp" "$root/src/world_particles.cpp" "$root/src/world_skin.cpp" "$root/src/world_animation.cpp" "$root/src/world_scene.cpp" "$root/src/ingame_vehicle.cpp" "$root/src/vehicle_loose.cpp" "$root/src/vehicle_damage.cpp" "$root/src/vehicle_rig.cpp" "$root/src/pilot_pose.cpp" "$root/src/pilot_motion.cpp" "$root/src/retail_camera.cpp" \
    "$root/src/vehicle_specs.cpp" "$root/src/vehicle_drawn.cpp" "$root/src/retail_vehicle_dynamics.cpp" "$root/src/dpc_mesh.cpp" "$root/src/bitmap_adapt.cpp" \
    "$root/src/renderer_z_base.cpp" "$root/src/vita_platform.cpp" -o "$out/pilot_vehicle_stream_test"
"$out/pilot_vehicle_stream_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/headlights_test.cpp" "$root/src/headlights.cpp" -o "$out/headlights_test"
"$out/headlights_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/far_shade_test.cpp" "$root/src/far_shade.cpp" -o "$out/far_shade_test"
"$out/far_shade_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/auto_res_test.cpp" "$root/src/auto_res.cpp" -o "$out/auto_res_test"
"$out/auto_res_test"
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/ui_depth_tiles_test.cpp" -o "$out/ui_depth_tiles_test"
"$out/ui_depth_tiles_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/pilot_motion_test.cpp" "$root/src/pilot_motion.cpp" "$root/src/pilot_pose.cpp" "$root/src/vehicle_rig.cpp" "$root/src/dpc_mesh.cpp" \
    -o "$out/pilot_motion_test"
"$out/pilot_motion_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/vehicle_sound_test.cpp" "$root/src/vehicle_sound.cpp" "$root/src/sound_bank.cpp" "$root/src/game_sound.cpp" "$root/src/retail_vehicle_sound.cpp" \
    "$root/src/fuel_audio.cpp" "$root/src/pilot_vehicle_stream.cpp" "$root/src/car_occlusion.cpp" \
    "$root/src/world_streaming.cpp" "$root/src/world_particles.cpp" "$root/src/world_skin.cpp" "$root/src/world_animation.cpp" "$root/src/world_scene.cpp" "$root/src/ingame_vehicle.cpp" "$root/src/vehicle_loose.cpp" "$root/src/vehicle_damage.cpp" "$root/src/vehicle_rig.cpp" "$root/src/pilot_pose.cpp" "$root/src/pilot_motion.cpp" "$root/src/retail_camera.cpp" \
    "$root/src/vehicle_specs.cpp" "$root/src/vehicle_drawn.cpp" "$root/src/retail_vehicle_dynamics.cpp" "$root/src/dpc_mesh.cpp" "$root/src/bitmap_adapt.cpp" \
    "$root/src/renderer_z_base.cpp" "$root/src/vita_platform.cpp" -o "$out/vehicle_sound_test"
"$out/vehicle_sound_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/game_sound_test.cpp" "$root/src/game_sound.cpp" "$root/src/world_sound.cpp" "$root/src/vehicle_sound.cpp" \
    "$root/src/retail_vehicle_sound.cpp" "$root/src/sound_bank.cpp" "$root/src/fuel_audio.cpp" "$root/src/pilot_vehicle_stream.cpp" \
    "$root/src/car_occlusion.cpp" "$root/src/vehicle_specs.cpp" "$root/src/vehicle_drawn.cpp" "$root/src/retail_vehicle_dynamics.cpp" \
    "$root/src/world_streaming.cpp" "$root/src/world_particles.cpp" "$root/src/world_skin.cpp" "$root/src/world_animation.cpp" "$root/src/world_scene.cpp" "$root/src/ingame_vehicle.cpp" "$root/src/vehicle_loose.cpp" "$root/src/vehicle_damage.cpp" "$root/src/vehicle_rig.cpp" "$root/src/pilot_pose.cpp" "$root/src/pilot_motion.cpp" "$root/src/retail_camera.cpp" \
    "$root/src/dpc_mesh.cpp" "$root/src/bitmap_adapt.cpp" "$root/src/renderer_z_base.cpp" "$root/src/vita_platform.cpp" \
    -o "$out/game_sound_test"
"$out/game_sound_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/flight_sound_test.cpp" "$root/src/race_flight_sound.cpp" "$root/src/game_sound.cpp" "$root/src/world_sound.cpp" "$root/src/vehicle_sound.cpp" \
    "$root/src/retail_vehicle_sound.cpp" "$root/src/sound_bank.cpp" "$root/src/fuel_audio.cpp" "$root/src/pilot_vehicle_stream.cpp" \
    "$root/src/car_occlusion.cpp" "$root/src/vehicle_specs.cpp" "$root/src/vehicle_drawn.cpp" "$root/src/retail_vehicle_dynamics.cpp" \
    "$root/src/world_streaming.cpp" "$root/src/world_particles.cpp" "$root/src/world_skin.cpp" "$root/src/world_animation.cpp" "$root/src/world_scene.cpp" "$root/src/ingame_vehicle.cpp" "$root/src/vehicle_loose.cpp" "$root/src/vehicle_damage.cpp" "$root/src/vehicle_rig.cpp" "$root/src/pilot_pose.cpp" "$root/src/pilot_motion.cpp" "$root/src/retail_camera.cpp" \
    "$root/src/dpc_mesh.cpp" "$root/src/bitmap_adapt.cpp" "$root/src/renderer_z_base.cpp" "$root/src/vita_platform.cpp" \
    -o "$out/flight_sound_test"
"$out/flight_sound_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/put_back_film_test.cpp" "$root/src/put_back_film.cpp" "$root/src/world_terrain.cpp" "${ground[@]}" "$root/src/race_flight_sound.cpp" "$root/src/race_rtc.cpp" "$root/src/race_flight.cpp" "$root/src/dpc_loader.cpp" "$root/src/game_sound.cpp" "$root/src/world_sound.cpp" "$root/src/vehicle_sound.cpp" \
    "$root/src/retail_vehicle_sound.cpp" "$root/src/sound_bank.cpp" "$root/src/fuel_audio.cpp" "$root/src/pilot_vehicle_stream.cpp" \
    "$root/src/car_occlusion.cpp" "$root/src/vehicle_specs.cpp" "$root/src/vehicle_drawn.cpp" "$root/src/retail_vehicle_dynamics.cpp" \
    "$root/src/world_streaming.cpp" "$root/src/world_particles.cpp" "$root/src/world_skin.cpp" "$root/src/world_animation.cpp" "$root/src/world_scene.cpp" "$root/src/ingame_vehicle.cpp" "$root/src/vehicle_loose.cpp" "$root/src/vehicle_damage.cpp" "$root/src/vehicle_rig.cpp" "$root/src/pilot_pose.cpp" "$root/src/pilot_motion.cpp" "$root/src/retail_camera.cpp" \
    "$root/src/dpc_mesh.cpp" "$root/src/bitmap_adapt.cpp" "$root/src/renderer_z_base.cpp" "$root/src/vita_platform.cpp" \
    -o "$out/put_back_film_test"
"$out/put_back_film_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/race_count_camera_test.cpp" "$root/src/race_count_camera.cpp" \
    -o "$out/race_count_camera_test"
"$out/race_count_camera_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/race_end_test.cpp" "$root/src/race_end.cpp" "$root/src/vehicle_specs.cpp" "$root/src/vehicle_drawn.cpp" "$root/src/retail_vehicle_dynamics.cpp" \
    "$root/src/race_rtc.cpp" "$root/src/race_flight.cpp" "$root/src/world_skin.cpp" "$root/src/world_animation.cpp" "$root/src/dpc_loader.cpp" "$root/src/bitmap_adapt.cpp" "$root/src/world_scene.cpp" \
    "$root/src/world_terrain.cpp" "${ground[@]}" "$root/src/ingame_vehicle.cpp" "$root/src/vehicle_loose.cpp" "$root/src/vehicle_damage.cpp" "$root/src/vehicle_rig.cpp" "$root/src/pilot_pose.cpp" "$root/src/pilot_motion.cpp" "$root/src/retail_camera.cpp" "$root/src/dpc_mesh.cpp" \
    "$root/src/renderer_z_base.cpp" "$root/src/vita_platform.cpp" -o "$out/race_end_test"
"$out/race_end_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/vehicle_drawn_test.cpp" "$root/src/vehicle_drawn.cpp" \
    -o "$out/vehicle_drawn_test"
"$out/vehicle_drawn_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/user_music_test.cpp" "$root/src/user_music.cpp" "$root/src/user_music_files.cpp" "$root/src/user_music_sound.cpp" \
    "$root/src/fuel_audio.cpp" "$root/src/dpc_mesh.cpp" -lpthread -o "$out/user_music_test"
"$out/user_music_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/game_music_test.cpp" "$root/src/game_music.cpp" "$root/src/fuel_audio.cpp" "$root/src/dpc_mesh.cpp" \
    -o "$out/game_music_test"
"$out/game_music_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/procedural_music_test.cpp" "$root/src/procedural_music.cpp" "$root/src/world_sound.cpp" \
    "$root/src/game_sound.cpp" "$root/src/vehicle_sound.cpp" "$root/src/retail_vehicle_sound.cpp" \
    "$root/src/sound_bank.cpp" "$root/src/fuel_audio.cpp" "$root/src/ingame_hud_menu.cpp" "$root/src/port_words.cpp" "$root/src/profile_stats.cpp" \
    "$root/src/pilot_vehicle_stream.cpp" "$root/src/car_occlusion.cpp" "$root/src/vehicle_specs.cpp" \
    "$root/src/vehicle_drawn.cpp" "$root/src/retail_vehicle_dynamics.cpp" "$root/src/world_streaming.cpp" \
    "$root/src/world_particles.cpp" "$root/src/world_skin.cpp" "$root/src/world_animation.cpp" "$root/src/world_scene.cpp" \
    "$root/src/ingame_vehicle.cpp" "$root/src/vehicle_loose.cpp" "$root/src/vehicle_damage.cpp" "$root/src/vehicle_rig.cpp" "$root/src/pilot_pose.cpp" \
    "$root/src/pilot_motion.cpp" "$root/src/retail_camera.cpp" "$root/src/dpc_mesh.cpp" \
    "$root/src/bitmap_adapt.cpp" "$root/src/renderer_z_base.cpp" "$root/src/vita_platform.cpp" \
    -o "$out/procedural_music_test"
"$out/procedural_music_test"

"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/music_mix_test.cpp" "$root/src/music_mix.cpp" "$root/src/race_music.cpp" "$root/src/game_music.cpp" "$root/src/procedural_music.cpp" "$root/src/world_sound.cpp" \
    "$root/src/game_sound.cpp" "$root/src/vehicle_sound.cpp" "$root/src/retail_vehicle_sound.cpp" \
    "$root/src/sound_bank.cpp" "$root/src/fuel_audio.cpp" "$root/src/ingame_hud_menu.cpp" "$root/src/port_words.cpp" "$root/src/profile_stats.cpp" \
    "$root/src/pilot_vehicle_stream.cpp" "$root/src/car_occlusion.cpp" "$root/src/vehicle_specs.cpp" \
    "$root/src/vehicle_drawn.cpp" "$root/src/retail_vehicle_dynamics.cpp" "$root/src/world_streaming.cpp" \
    "$root/src/world_particles.cpp" "$root/src/world_skin.cpp" "$root/src/world_animation.cpp" "$root/src/world_scene.cpp" \
    "$root/src/ingame_vehicle.cpp" "$root/src/vehicle_loose.cpp" "$root/src/vehicle_damage.cpp" "$root/src/vehicle_rig.cpp" "$root/src/pilot_pose.cpp" \
    "$root/src/pilot_motion.cpp" "$root/src/retail_camera.cpp" "$root/src/dpc_mesh.cpp" \
    "$root/src/bitmap_adapt.cpp" "$root/src/renderer_z_base.cpp" "$root/src/vita_platform.cpp" \
    -o "$out/music_mix_test"
"$out/music_mix_test"

# The music of races is a player of its own, and the one of Free Ride stays as it is, to the byte. Whoever changes that one
# on purpose listens to it and puts the new sums here (shasum -a 256 FILE).
(cd "$root" && { command -v shasum >/dev/null && shasum -a 256 -c - || sha256sum -c -; } >"$out/free_ride_music.txt" <<'SUMS'
540cb0ed942ed033a8b88d800ac856a52b104cb7182e0c0491e3d46081e687d9  src/procedural_music.cpp
75fb048e8b310d319c17c1f05bbea277e353986373fdb38bdef459018c74561e  src/procedural_mix.h
d85dd9ca5415b02d204bb2348cf9f385119e90137b262ec7e8af5de4956a15a7  src/music_loudness.h
7daeafa0ab2c01bda57a784caedf2ce5f4835fc8b5383bf1af2a2946b7eb1688  include/fuelgx/procedural_music.h
SUMS
) || { cat "$out/free_ride_music.txt"; echo "FAIL: the player of the Free Ride music was changed"; exit 1; }
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tests/race_music_test.cpp" "$root/src/race_music.cpp" "$root/src/fuel_audio.cpp" "$root/src/dpc_mesh.cpp" \
    -o "$out/race_music_test"
running=() # Its parts do not depend on each other
for part in "heat loud damage evenings race" "beats swing starts slow" awful; do
    "$out/race_music_test" $part &
    running+=($!)
done
for pid in "${running[@]}"; do wait "$pid"; done
"$cxx" -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti -I"$root/include" -I"$root/src" \
    "$root/tools/race_pack_render.cpp" "$root/src/race_music.cpp" "$root/src/fuel_audio.cpp" "$root/src/dpc_mesh.cpp" \
    -o "$out/race_pack_render" # Plays a pack without the game (docs/RACE_MUSIC.md)

# The translator driver (tests/hlsl2cg_host.cpp + src/hlsl2cg) is only built here, so that a broken tree fails this
# script. Running it needs the shader sources and the Python translator: python3 tools/compare_hlsl2cg.py
# (docs/TRANSLATOR.md). The library files are compiled the way the Vita build compiles them (no exceptions, no RTTI).
objs=""
for f in "$root"/src/hlsl2cg/*.cpp; do
    o="$out/$(basename "$f" .cpp).o"
    "$cxx" -std=c++17 -Wall -Wextra -O1 -g -fno-exceptions -fno-rtti -I"$root/src" -c "$f" -o "$o"
    objs="$objs $o"
done
"$cxx" -std=c++17 -Wall -Wextra -O1 -g -I"$root/src" "$root/tests/hlsl2cg_host.cpp" $objs -o "$out/hlsl2cg_host"
echo "hlsl2cg_host: built"

# README.md and docs/ point at nothing that is not there
python3 -B "$root/tools/check_docs.py" "$root"

# The model of the display queue for races on the console
python3 -B "$root/tools/on_time.py" --test
python3 -B "$root/tools/flip_report.py" --test
