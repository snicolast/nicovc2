# ctest "boot": runs the program from the reset for STEPS instructions on MAME's
# i960 interpreter (HARNESS) and as recompiled code (GAME) and compares global
# registers and RAM. Without the ROM's data ctest reports it skipped.
if(NOT EXISTS ${DATA}/program.bin)
    message("${DATA}/program.bin not found, ROM data missing: skipped")
    return()
endif()
file(MAKE_DIRECTORY ${OUT})
# the harness is NicoEngine's: what src/runtime/vc2_board.h tells the game's own board
set(BOARD --board 2a --guns 137 630 36 425 --guns2 134 627 36 425)
execute_process(COMMAND ${HARNESS} --image ${DATA}/program.bin --steps ${STEPS} ${BOARD} --dump ${OUT}/harness.bin
    RESULT_VARIABLE r OUTPUT_QUIET)
if(r)
    message(FATAL_ERROR "the interpreter failed: ${r}")
endif()
execute_process(COMMAND ${GAME} --image ${DATA}/program.bin --steps ${STEPS} --dump ${OUT}/game.bin
    RESULT_VARIABLE r OUTPUT_QUIET)
if(r)
    message(FATAL_ERROR "the recompiled program failed: ${r}")
endif()
execute_process(COMMAND ${CMAKE_COMMAND} -E compare_files ${OUT}/harness.bin ${OUT}/game.bin RESULT_VARIABLE r)
if(r)
    message(FATAL_ERROR "recompiled code and interpreter differ after ${STEPS} instructions")
endif()
message("same state after ${STEPS} instructions")
