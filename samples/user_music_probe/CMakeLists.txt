# Only when tools/build_user_music.sh and make_tones.sh of this folder have run
set(PROBE_TONES "${CMAKE_SOURCE_DIR}/.deps/probe-tones" CACHE PATH "What make_tones.sh made")
file(GLOB probe_tones CONFIGURE_DEPENDS "${PROBE_TONES}/*")
if(NOT probe_tones OR NOT EXISTS "${FUEL_USER_MUSIC_DIR}/user_music.suprx")
  return()
endif()
add_executable(user_music_probe main.cpp)
target_compile_options(user_music_probe PRIVATE -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti)
target_include_directories(user_music_probe PRIVATE "${CMAKE_SOURCE_DIR}/src")
target_link_libraries(user_music_probe PRIVATE fuelgx_gxm SceIofilemgr_stub ScePower_stub)
vita_create_self(user_music_probe.self user_music_probe UNSAFE)
set(VITA_PACK_VPK_FLAGS " -a \"${FUEL_USER_MUSIC_DIR}/user_music.suprx=user_music.suprx\"")
foreach(tone IN LISTS probe_tones)
  get_filename_component(name "${tone}" NAME)
  string(APPEND VITA_PACK_VPK_FLAGS " -a \"${tone}=tones/${name}\"")
endforeach()
vita_create_vpk(user_music_probe.vpk FBUM00001 user_music_probe.self
  VERSION 01.00
  NAME "My Music check"
)
