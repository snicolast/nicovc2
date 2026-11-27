# ctest "interpreters": the game with the recompiled 68000 and TGP programs
# against the same run with both interpreted (M68K_INTERPRETER, TGP_INTERPRETER):
# the sound written and the machine state must be identical. Without the ROM's
# data ctest reports it skipped.
if(NOT EXISTS ${DATA}/program.bin OR NOT EXISTS ${DATA}/sound_program.bin)
    message("program.bin or sound_program.bin not in ${DATA}, ROM data missing: skipped")
    return()
endif()
file(MAKE_DIRECTORY ${OUT})
# both runs at once (two processes, so about half the time): execute_process starts its
# commands together, each one's output going to the next one's input, which neither reads
# (the little the first prints fits in the pipe)
execute_process(
    COMMAND ${GAME} --image ${DATA}/program.bin --steps ${STEPS} --dump ${OUT}/native.bin --wav ${OUT}/native.wav
    COMMAND ${CMAKE_COMMAND} -E env M68K_INTERPRETER=1 TGP_INTERPRETER=1
            ${GAME} --image ${DATA}/program.bin --steps ${STEPS} --dump ${OUT}/interp.bin --wav ${OUT}/interp.wav
    RESULTS_VARIABLE r OUTPUT_QUIET)
list(GET r 0 r_native)
list(GET r 1 r_interp)
if(NOT r_native STREQUAL "0")
    message(FATAL_ERROR "the run with recompiled programs failed: ${r_native}")
endif()
if(NOT r_interp STREQUAL "0")
    message(FATAL_ERROR "the run with interpreters failed: ${r_interp}")
endif()
foreach(f bin wav)
    execute_process(COMMAND ${CMAKE_COMMAND} -E compare_files ${OUT}/native.${f} ${OUT}/interp.${f} RESULT_VARIABLE r)
    if(r)
        message(FATAL_ERROR "recompiled and interpreted runs differ (${f})")
    endif()
endforeach()
message("same sound and state after ${STEPS} instructions")
