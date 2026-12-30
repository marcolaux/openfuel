cmake_minimum_required(VERSION 3.16)

# Configure with the vitasdk toolchain file, e.g.
#   cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=$HOME/projects/vitasdk/share/vita.toolchain.cmake
# (see docs/BUILD.md).
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  message(FATAL_ERROR "Pass -DCMAKE_TOOLCHAIN_FILE=<vitasdk>/share/vita.toolchain.cmake (see docs/BUILD.md)")
endif()

project(fuel-vita C CXX)
include("${VITASDK}/share/vita.cmake" REQUIRED)

# Guaranteed room for the SCE data that vita-elf-create appends to the text segment (docs/BUILD.md).
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} \"-Wl,-T,${CMAKE_CURRENT_SOURCE_DIR}/tools/vita_text_slack.ld\"")

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

# sys/single_threaded.h: atomic std::shared_ptr counts. For every target, the inline functions are shared between them.
include_directories(BEFORE "${CMAKE_CURRENT_SOURCE_DIR}/src/toolchain")

# GXM back end library (docs/BACKEND.md)
add_library(fuelgx_gxm STATIC
  src/gxm_device.cpp
  src/gxm_memory.cpp
  src/gxm_renderer.cpp
  src/gxm_state.cpp
  src/gxm_texture.cpp
  src/gxm_bitmap.cpp
  src/bitmap_adapt.cpp
  src/dpc_loader.cpp
  src/gxm_buffers.cpp
  src/gxm_shader.cpp
  src/gxm_shader_cache.cpp
  src/gxm_shader_build.cpp
  src/gxm_targets.cpp
  src/gxm_queue.cpp
  src/gxm_postfx.cpp
  src/gxm_draw2d.cpp
  src/gxm_draw3d.cpp
  src/gxm_quadpool.cpp
  src/gxm_uniforms.cpp
  src/gxm_gamenames.cpp
  src/gxm_drawgame.cpp
  src/renderer_z_base.cpp
  src/camera_scatter.cpp
  src/dpc_mesh.cpp
  src/world_scene.cpp
  src/retail_decals.cpp
  src/retail_water.cpp
  src/world_terrain.cpp
  src/retail_vegetation.cpp
  src/retail_vegetation_clearings.cpp
  src/retail_vegetation_gxm.cpp
  src/retail_automesh.cpp
  src/retail_props.cpp
  src/retail_ground.cpp
  src/retail_ground_draw.cpp
  src/retail_ground_field.cpp
  src/retail_ground_mesh.cpp
  src/retail_ground_noise.cpp
  src/retail_ground_roads.cpp
  src/retail_race_route.cpp
  src/retail_ground_surface.cpp
  src/world_particles.cpp
  src/world_skin.cpp
  src/world_animation.cpp
  src/falling_scenery.cpp
  src/put_back_film.cpp
  src/world_streaming.cpp
  src/world_flyby.cpp
  src/ingame_vehicle.cpp
  src/vehicle_effects.cpp
  src/vehicle_debris.cpp
  src/vehicle_effects_gxm.cpp
  src/vehicle_sparks.cpp
  src/vehicle_patches.cpp
  src/screen_effects.cpp
  src/snow_tank.cpp
  src/snow_tank_gxm.cpp
  src/wind_tank.cpp
  src/wind_tank_gxm.cpp
  src/rain_tank.cpp
  src/rain_tank_gxm.cpp
  src/lightning.cpp
  src/lightning_gxm.cpp
  src/tornado.cpp
  src/tornado_gxm.cpp
  src/auto_res.cpp
  src/gxm_autores.cpp
  src/screen_effects_gxm.cpp
  src/retail_ai_driver.cpp
  src/retail_camera.cpp
  src/vehicle_rig.cpp
  src/vehicle_damage.cpp
  src/pilot_fall.cpp
  src/vehicle_loose.cpp
  src/livery_wreck.cpp
  src/coarse_shadow.cpp
  src/mesh_order.cpp
  src/mesh_pieces.cpp
  src/object_haze.cpp
  src/pilot_motion.cpp
  src/pilot_pose.cpp
  src/retail_vehicle_dynamics.cpp
  src/retail_vehicle_sound.cpp
  src/vehicle_sound.cpp
  src/sound_bank.cpp
  src/game_sound.cpp
  src/game_music.cpp
  src/procedural_music.cpp
  src/race_music.cpp
  src/music_mix.cpp
  src/user_music.cpp
  src/user_music_files.cpp
  src/user_music_sound.cpp
  src/world_sound.cpp
  src/vehicle_specs.cpp
  src/vehicle_drawn.cpp
  src/loose_objects.cpp
  src/pilot_vehicle_stream.cpp
  src/ai_traffic.cpp
  src/retail_traffic.cpp
  src/physic_collision.cpp
  src/race_rtc.cpp
  src/race_flight.cpp
  src/race_count_camera.cpp
  src/race_end.cpp
  src/race_flight_sound.cpp
  src/zone_notice.cpp
  src/compass_marks.cpp
  src/find_notices.cpp
  src/race_signs.cpp
  src/vista_signs.cpp
  src/maverick_model.cpp
  src/retail_light.cpp
  src/retail_shadow.cpp
  src/car_occlusion.cpp
  src/headlights.cpp
  src/far_shade.cpp
  src/far_shade_draw.cpp
  src/gxm_headlights.cpp
  src/retail_sky_cube.cpp
  src/race_weather.cpp
  src/weather_daylight.cpp
  src/ingame_hud_menu.cpp
  src/profile_stats.cpp
  src/menu_script.cpp
  src/menu_draw.cpp
  src/menu_stage.cpp
  src/game_menu.cpp
  src/race_display.cpp
  src/menu_options.cpp
  src/controls.cpp
  src/language.cpp
  src/port_words.cpp
  src/start_check.cpp
  src/menu_profile.cpp
  src/menu_profile_data.cpp
  src/menu_screens.cpp
  src/menu_map.cpp
  src/menu_map_data.cpp
  src/menu_map_page.cpp src/menu_editor.cpp src/menu_editor_data.cpp src/menu_editor_page.cpp src/menu_editor_roads.cpp src/gps_route.cpp src/gps_route_roads.cpp
  src/race_results.cpp
  src/menu_game_data.cpp
  src/fuel_audio.cpp
  src/uniform_layout.cpp
  src/hlsl2cg/tables.cpp
  src/hlsl2cg/items.cpp
  src/hlsl2cg/preproc.cpp
  src/hlsl2cg/translate.cpp
  src/vita_platform.cpp
  src/tsc_console.cpp
  src/gxm_console_diag.cpp
  src/thread_guard.cpp
  src/heap_watch.cpp
  src/perf_probe.cpp
  src/frame_workers.cpp
  src/load_turn.cpp
  src/start_screen.cpp
  src/vita_notice.cpp
  src/film_player.cpp
  src/tutorials.cpp
  src/fast_minmax.cpp
)
set_source_files_properties(src/gxm_uniforms.cpp PROPERTIES COMPILE_DEFINITIONS FUELGX_UNIFORMS_TU=1)
set_source_files_properties(
  src/gxm_bitmap.cpp
  src/gxm_buffers.cpp
  src/gxm_draw2d.cpp
  src/gxm_drawgame.cpp
  src/gxm_queue.cpp
  src/gxm_shader_build.cpp
  src/gxm_texture.cpp
  src/gxm_uniforms.cpp
  src/uniform_layout.cpp
  src/retail_ground_draw.cpp
  src/world_scene.cpp
  src/world_streaming.cpp
  PROPERTIES COMPILE_OPTIONS -O3
)
target_include_directories(fuelgx_gxm PUBLIC include PRIVATE src)
target_compile_options(fuelgx_gxm PRIVATE -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti)

# Plays the .bik films of the copied game (tools/build_ffmpeg_vita.sh, LGPL). Without it the game goes on without films.
set(FUEL_FFMPEG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.deps/ffmpeg-vita" CACHE PATH "The FFmpeg of tools/build_ffmpeg_vita.sh; empty: none")
if(FUEL_FFMPEG_DIR AND EXISTS "${FUEL_FFMPEG_DIR}/include/libavcodec/binkrows.h" AND EXISTS "${FUEL_FFMPEG_DIR}/lib/libavformat.a")
  message(STATUS "Bink films: FFmpeg in ${FUEL_FFMPEG_DIR}")
  target_sources(fuelgx_gxm PRIVATE src/bink_pipeline.cpp)
  target_compile_definitions(fuelgx_gxm PUBLIC FUELGX_HAVE_FFMPEG=1)
  target_include_directories(fuelgx_gxm PRIVATE "${FUEL_FFMPEG_DIR}/include")
  target_link_libraries(fuelgx_gxm PUBLIC
    "${FUEL_FFMPEG_DIR}/lib/libavformat.a"
    "${FUEL_FFMPEG_DIR}/lib/libavcodec.a"
    "${FUEL_FFMPEG_DIR}/lib/libavutil.a")
else()
  message(STATUS "Bink films: not in this build (tools/build_ffmpeg_vita.sh)")
endif()

# The decoders of the player's own music, a module beside the program (tools/build_user_music.sh, LGPL). Without it the option
# MUSIC finds nothing to play such files with.
set(FUEL_USER_MUSIC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.deps/user-music-vita" CACHE PATH "Where user_music.suprx is; empty: none")

target_link_libraries(fuelgx_gxm PUBLIC
  SceGxm_stub
  SceShaccCg_stub
  SceCommonDialog_stub
  SceDisplay_stub
  SceLibKernel_stub
  SceKernelModulemgr_stub
  SceProcessmgr_stub
  SceCtrl_stub
  SceAppUtil_stub
  SceAudio_stub
  ScePower_stub
  SceIofilemgr_stub
  stdc++
  m
)
target_link_options(fuelgx_gxm PUBLIC "-Wl,--wrap=sceClibPrintf"
  "-Wl,-u,__cxa_guard_acquire" # src/thread_guard.cpp, not libstdc++.a
  "-Wl,--wrap=_sbrk_r" "-Wl,-u,__wrap__sbrk_r") # src/heap_watch.cpp

# Diagnosis: who holds the C heap (docs/CONSOLE_TESTING.md). Slower; never for a release.
option(FUELGX_HEAP_SITES "log the callers of every live heap block" OFF)
if(FUELGX_HEAP_SITES)
  target_sources(fuelgx_gxm PRIVATE src/heap_sites.cpp)
  target_compile_definitions(fuelgx_gxm PUBLIC FUELGX_HEAP_SITES=1)
  target_compile_options(fuelgx_gxm PUBLIC -funwind-tables)
  target_link_options(fuelgx_gxm PUBLIC "-Wl,--wrap=malloc" "-Wl,--wrap=free" "-Wl,--wrap=calloc" "-Wl,--wrap=realloc"
    "-Wl,--wrap=memalign" "-Wl,-u,__wrap_malloc")
endif()

add_subdirectory(samples/gxm_smoke)
add_subdirectory(samples/cg_batch)
add_subdirectory(samples/backend_boot)
add_subdirectory(samples/backend_draw2d)
add_subdirectory(samples/backend_engine)
add_subdirectory(samples/backend_dpc)
add_subdirectory(samples/backend_targets)
add_subdirectory(samples/backend_quadpool)
add_subdirectory(samples/backend_shaders)
add_subdirectory(samples/backend_gameshader)
add_subdirectory(samples/user_music_probe)
add_subdirectory(samples/fuel_boot)
add_subdirectory(samples/fuel_ingame)
add_subdirectory(samples/backend_dpc3d)

# Library-internal self-tests (src/gxm_texture_selftest.cpp, samples/backend_texture). ON by default, for the samples.
option(FUELGX_SELFTEST "Build the library self-tests and their samples" ON)
if(FUELGX_SELFTEST)
  target_sources(fuelgx_gxm PRIVATE src/gxm_texture_selftest.cpp)
  target_compile_definitions(fuelgx_gxm PUBLIC FUELGX_SELFTEST=1)
  add_subdirectory(samples/backend_texture)
  target_sources(fuelgx_gxm PRIVATE src/gxm_draw3d_selftest.cpp)
  add_subdirectory(samples/backend_draw3d)
  target_sources(fuelgx_gxm PRIVATE src/gxm_uniform_probe_selftest.cpp)
  add_subdirectory(samples/backend_uniprobe)
endif()
