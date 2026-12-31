add_executable(fuel_ingame main.cpp)
target_compile_options(fuel_ingame PRIVATE -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti)
target_link_libraries(fuel_ingame PRIVATE fuelgx_gxm)
string(REGEX REPLACE "gcc([^/]*)$" "size\\1" fuel_size "${CMAKE_C_COMPILER}")
add_custom_command(TARGET fuel_ingame POST_BUILD VERBATIM
  COMMAND ${CMAKE_COMMAND} "-DSIZE=${fuel_size}" "-DPROGRAM=$<TARGET_FILE:fuel_ingame>" -DLIMIT=2500000
          -P "${CMAKE_SOURCE_DIR}/tools/check_bss.cmake")

# UNSAFE: fuelgx_gxm loads libshacccg.suprx with sceKernelLoadStartModule.
vita_create_self(fuel_ingame.self fuel_ingame UNSAFE)
# LiveArea pictures: retail artwork, so not in the repository. tools/make_livearea.py makes them in this folder.
# The glob is looked at again in every build, so the first build after the tool has run takes them in.
set(FUEL_LIVEAREA_DIR "$ENV{HOME}/Projects/vita3k/runs/livearea_retail" CACHE PATH "LiveArea pictures of FUELIG001")
file(GLOB livearea_found CONFIGURE_DEPENDS "${FUEL_LIVEAREA_DIR}/*.png")
set(livearea_files)
foreach(entry icon0.png:icon0.png pic0.png:pic0.png bg.png:livearea/contents/bg.png
              startup.png:livearea/contents/startup.png)
  string(REPLACE ":" ";" entry ${entry})
  list(GET entry 0 name)
  list(GET entry 1 place)
  if(EXISTS "${FUEL_LIVEAREA_DIR}/${name}")
    list(APPEND livearea_files "${FUEL_LIVEAREA_DIR}/${name}|sce_sys/${place}")
  endif()
endforeach()
list(LENGTH livearea_files livearea_length)
# Not as FILE arguments of vita_create_vpk: the SDK's macro cuts those at a space in the path. Quoted flags survive it.
set(VITA_PACK_VPK_FLAGS "")
set(vpk_extra_sources)
if(livearea_length EQUAL 4) # all four
  list(APPEND livearea_files
       "${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/livearea/contents/template.xml|sce_sys/livearea/contents/template.xml")
  foreach(entry IN LISTS livearea_files)
    string(REPLACE "|" ";" entry "${entry}")
    list(GET entry 0 source)
    list(GET entry 1 place)
    string(APPEND VITA_PACK_VPK_FLAGS " -a \"${source}=${place}\"")
    list(APPEND vpk_extra_sources "${source}")
  endforeach()
else()
  message(STATUS "FUELIG001 is packaged without LiveArea pictures: run tools/make_livearea.py (${FUEL_LIVEAREA_DIR})")
endif()

# What a player needs besides the copied game travels in the package (docs/SHADERS.md 11.11): the request tables always, the
# shader programs and the music packs when they are there. None of the latter is in the repository; a release has them in data/.
macro(fuel_bundle source place)
  string(APPEND VITA_PACK_VPK_FLAGS " -a \"${source}=${place}\"")
  list(APPEND vpk_extra_sources "${source}")
endmacro()
foreach(table requests.tsv techniques.tsv)
  fuel_bundle("${CMAKE_SOURCE_DIR}/data/shaderlib/${table}" "shaderlib/${table}")
endforeach()

set(FUEL_SHADERS_DIR "${CMAKE_SOURCE_DIR}/data/shaders" CACHE PATH "shadercache.pack, shadervariants.pack, index.txt and usedshaders.txt for app0:shaders/")
if(EXISTS "${FUEL_SHADERS_DIR}/shadercache.pack" AND
   EXISTS "${FUEL_SHADERS_DIR}/shadervariants.pack" AND
   EXISTS "${FUEL_SHADERS_DIR}/index.txt")
  foreach(file shadercache.pack shadervariants.pack index.txt usedshaders.txt)
    if(EXISTS "${FUEL_SHADERS_DIR}/${file}")
      fuel_bundle("${FUEL_SHADERS_DIR}/${file}" "shaders/${file}")
    endif()
  endforeach()
  message(STATUS "FUELIG001 is packaged with the shader programs in ${FUEL_SHADERS_DIR}")
  # The programs that tours used and that a first start would not read ahead (tools/check_used_shaders.py)
  set(FUEL_USED_LISTS "$ENV{HOME}/Projects/vita3k/runs/console" CACHE PATH "folder with usedshaders*.txt of tours, to check the list of the package")
  if(EXISTS "${FUEL_USED_LISTS}")
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_FOUND)
      execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/check_used_shaders.py" "${FUEL_SHADERS_DIR}" "${FUEL_USED_LISTS}"
        RESULT_VARIABLE used_result OUTPUT_VARIABLE used_text ERROR_VARIABLE used_text)
      if(NOT used_result EQUAL 0)
        message(WARNING "${used_text}")
      endif()
    endif()
  endif()
else()
  message(STATUS "FUELIG001 is packaged without shader programs (none in ${FUEL_SHADERS_DIR})")
endif()

set(FUEL_MUSIC_PACK "${CMAKE_SOURCE_DIR}/data/music/freeride_proc.pack" CACHE FILEPATH "The procedural free-ride music for app0:music/")
if(EXISTS "${FUEL_MUSIC_PACK}")
  fuel_bundle("${FUEL_MUSIC_PACK}" "music/freeride_proc.pack")
  message(STATUS "FUELIG001 is packaged with the procedural music ${FUEL_MUSIC_PACK}")
else()
  message(STATUS "FUELIG001 is packaged without the procedural music (no ${FUEL_MUSIC_PACK})")
endif()

# The music for races, one pack for each riff (docs/RACE_MUSIC.md). Without them races play the game's own.
set(FUEL_RACE_MUSIC_DIR "${CMAKE_SOURCE_DIR}/data/music" CACHE PATH "Folder with race_motor.pack and others for app0:music/")
foreach(riff motor diesel longroad)
  if(EXISTS "${FUEL_RACE_MUSIC_DIR}/race_${riff}.pack")
    fuel_bundle("${FUEL_RACE_MUSIC_DIR}/race_${riff}.pack" "music/race_${riff}.pack")
    message(STATUS "FUELIG001 is packaged with race_${riff}.pack")
  endif()
endforeach()

if(TARGET fuelgx_gxm AND FUEL_FFMPEG_DIR AND EXISTS "${FUEL_FFMPEG_DIR}/COPYING.LGPLv2.1") # the program is linked with it
  fuel_bundle("${FUEL_FFMPEG_DIR}/COPYING.LGPLv2.1" "licenses/FFmpeg-LGPLv2.1.txt")
endif()
if(FUEL_USER_MUSIC_DIR AND EXISTS "${FUEL_USER_MUSIC_DIR}/user_music.suprx")
  fuel_bundle("${FUEL_USER_MUSIC_DIR}/user_music.suprx" "user_music.suprx")
  if(NOT FUEL_FFMPEG_DIR OR NOT EXISTS "${FUEL_FFMPEG_DIR}/COPYING.LGPLv2.1")
    fuel_bundle("${FUEL_USER_MUSIC_DIR}/COPYING.LGPLv2.1" "licenses/FFmpeg-LGPLv2.1.txt")
  endif()
  message(STATUS "FUELIG001 is packaged with the decoders of MY MUSIC")
else()
  message(STATUS "FUELIG001 is packaged without the decoders of MY MUSIC (tools/build_user_music.sh)")
endif()
# NOTICE says which text is for what; LICENSE is the project's own.
fuel_bundle("${CMAKE_SOURCE_DIR}/NOTICE" "licenses/NOTICE.txt")
fuel_bundle("${CMAKE_SOURCE_DIR}/LICENSE" "licenses/LICENSE.txt")
foreach(text newlib.txt VitaSDK.txt GCC-runtime.txt FFmpeg-other-notices.txt)
  fuel_bundle("${CMAKE_SOURCE_DIR}/licenses/${text}" "licenses/${text}")
endforeach()

# The console takes only NN.NN: 01.01 is version 1.0.1, 01.10 would be 1.1 (vpk_names() in tools/release_assets.py).
vita_create_vpk(fuel_ingame.vpk FUELIG001 fuel_ingame.self
  VERSION 01.01
  NAME "FUEL"
)
if(vpk_extra_sources) # pack again when any bundled asset changes
  add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/fuel_ingame.vpk.out" APPEND DEPENDS ${vpk_extra_sources})
endif()
