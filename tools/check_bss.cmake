# Fails the build when the zeroed memory of the program passes a limit: the console sets it aside from the first moment to the
# last, and a race has little to spare. FFmpeg's tables once took 16 MiB that way, and the first race ran out of memory.
#   cmake -DSIZE=arm-vita-eabi-size -DPROGRAM=fuel_ingame -DLIMIT=2500000 -P tools/check_bss.cmake
execute_process(COMMAND "${SIZE}" "${PROGRAM}" OUTPUT_VARIABLE out RESULT_VARIABLE wrong)
if(wrong OR NOT out MATCHES "\n *[0-9]+[ \t]+[0-9]+[ \t]+([0-9]+)")
  message(FATAL_ERROR "${SIZE} does not tell the size of ${PROGRAM}")
endif()
if(CMAKE_MATCH_1 GREATER LIMIT)
  message(FATAL_ERROR "${PROGRAM}: ${CMAKE_MATCH_1} bytes of bss, at most ${LIMIT} are allowed. "
                      "arm-vita-eabi-nm -S --size-sort shows the largest.")
endif()
message(STATUS "bss: ${CMAKE_MATCH_1} of at most ${LIMIT} bytes")
