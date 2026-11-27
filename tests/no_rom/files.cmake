# Stand-in for build/gen/files.cmake (written by tools/recomp.py from the ROM), so that
# everything builds without the ROM: the GitHub workflow copies this file to build/gen.
# VC2_NO_ROM also puts the stand-ins of this folder in place of the other two programs
# made from the ROM, the geometry coprocessor's and the sound board's (CMakeLists.txt).
set(VC2_NO_ROM ON)
set(GEN_SOURCES ${CMAKE_SOURCE_DIR}/tests/no_rom/i960_gen.cpp)
