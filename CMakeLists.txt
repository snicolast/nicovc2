cmake_minimum_required(VERSION 3.20)
project(VirtuaCop2Native C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# No C++ modules anywhere. Without this, CMake 3.28 and later have Ninja scan
# every C++20 file for them first (SDL's C++ files on Windows too, which take
# our standard): steps with nothing to find, where the first MSVC build stopped
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

if(WIN32 AND NOT MSVC)
    # clang or GCC for Windows (llvm-mingw, MinGW-w64): their C++ runtime goes
    # inside each program, so nothing of the toolchain is needed next to it
    add_link_options(-static)
endif()
if(MSVC)
    add_compile_options(/bigobj /utf-8)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
    # -O2: the generated code is large, and -O3 only makes it slower to build
    set(CMAKE_C_FLAGS_RELEASE "-O2")
    set(CMAKE_CXX_FLAGS_RELEASE "-O2")
endif()

# What is downloaded at build time (third_party/deps.txt: name, file, URL, SHA256): SDL3, NicoEngine
# and the HD pack. build.bat and hub.toml download them first into third_party/downloads; a copy
# there is used instead of the URL, so a file saved there by hand works too.
include(FetchContent)
function(vc2_dep name)
    file(STRINGS ${CMAKE_SOURCE_DIR}/third_party/deps.txt line REGEX "^${name} ")
    string(STRIP "${line}" line)
    string(REGEX REPLACE "[ \t]+" ";" line "${line}")
    list(GET line 1 file)
    list(GET line 2 url)
    list(GET line 3 hash)
    if(EXISTS ${CMAKE_SOURCE_DIR}/third_party/downloads/${file})
        set(url ${CMAKE_SOURCE_DIR}/third_party/downloads/${file})
    endif()
    set(${name}_URL ${url} PARENT_SCOPE)
    set(${name}_HASH SHA256=${hash} PARENT_SCOPE)
endfunction()

# NicoEngine: the Model 2 board the game runs on, its sound, what is on screen and the stage's map
# are the engine's Model 2 kit (its model2/, docs/MODEL2_BOARD.md there), and so are the tools that
# recompile the ROM's programs (its tools/model2/, run by tools/*.py here). Its sources are compiled
# into the game, from that repository at the commit deps.txt fixes (tools/pin_engine.py moves it), or
# from a checkout:
#   cmake ... -DNICO_ENGINE_DIR=<a NicoEngine checkout>
# Unpacked with the time of unpacking on its files, not the commit's (DOWNLOAD_EXTRACT_TIMESTAMP
# FALSE): it lands in the same folder whatever its version, and with older times what the last build
# made of the previous one would not be built again
set(NICO_ENGINE_DIR "" CACHE PATH "A NicoEngine checkout (empty: downloaded at the commit in third_party/deps.txt)")
file(TO_CMAKE_PATH "${NICO_ENGINE_DIR}" NICO_ENGINE_DIR)
if(NOT NICO_ENGINE_DIR)
    vc2_dep(NicoEngine)
    # (SOURCE_SUBDIR: a folder with no CMakeLists.txt, so only its sources are taken, not its project)
    FetchContent_Declare(nicoengine
        URL ${NicoEngine_URL}
        URL_HASH ${NicoEngine_HASH}
        DOWNLOAD_EXTRACT_TIMESTAMP FALSE
        SOURCE_SUBDIR model2/board)
    FetchContent_MakeAvailable(nicoengine)
    set(NICO_ENGINE_DIR ${nicoengine_SOURCE_DIR})   # (not in the cache: the next configure takes the commit fixed then)
endif()
if(NOT EXISTS ${NICO_ENGINE_DIR}/model2/motion/object_motion.cpp)
    message(FATAL_ERROR "The NicoEngine in ${NICO_ENGINE_DIR} has no Model 2 kit with the objects' motion (model2/motion): pin a newer one (tools/pin_engine.py)")
endif()
# The game had its own copy of these headers before it took NicoEngine's. An update that only
# copies files over an older folder (update.bat's first one after a "Download ZIP") leaves them,
# and the compiler would find them before the engine's: out of the way they go
foreach(old
        audio/m68k_native.h audio/scsp.h audio/scspdsp.h audio/sound_board.h audio/sound_host.h
        runtime/dump_state.h runtime/eeprom93c46.h runtime/i960_rt.h runtime/mb86233.h runtime/memory.h
        runtime/model2_board.h runtime/model2_burst.h runtime/model2_tgp.h runtime/tgp_native.h
        scene/board.h scene/draw_list.h scene/mesh.h
        world/m2_model.h world/view.h world/weld.h world/world.h)
    if(EXISTS ${CMAKE_SOURCE_DIR}/src/${old})
        get_filename_component(to ${CMAKE_SOURCE_DIR}/out/update_backup/before_nicoengine/src/${old} DIRECTORY)
        file(MAKE_DIRECTORY ${to})
        file(RENAME ${CMAKE_SOURCE_DIR}/src/${old} ${CMAKE_SOURCE_DIR}/out/update_backup/before_nicoengine/src/${old})
        message(STATUS "src/${old} is NicoEngine's now: the old one is in out/update_backup/before_nicoengine")
    endif()
endforeach()

message(STATUS "The Model 2 kit: NicoEngine's, from ${NICO_ENGINE_DIR}")
include(${NICO_ENGINE_DIR}/model2/kit.cmake)

# Code generated from the ROM before CMake runs (derived from the ROM, never
# version-controlled): the i960 program by tools/recomp.py and the geometry
# coprocessor's program by tools/recomp_tgp.py. build.bat and tools/build.sh
# run both.
#
# Without the ROM (the GitHub workflow): tests/no_rom/files.cmake copied to
# build/gen sets VC2_NO_ROM, and empty stand-ins take the place of the three
# programs made from the ROM, so the game and every test still compile and
# link. Such a game is never run; the tests that need the ROM's data skip.
set(GEN_DIR ${CMAKE_SOURCE_DIR}/build/gen)
if(NOT EXISTS ${GEN_DIR}/files.cmake)
    message(FATAL_ERROR "build/gen is missing: run build.bat (Windows) or tools/build.sh, which extract the ROM and recompile it before calling CMake")
endif()
include(${GEN_DIR}/files.cmake)
set(DATA_DIR ${CMAKE_SOURCE_DIR}/data)
if(VC2_NO_ROM)
    message(STATUS "No ROM: the programs made from it are empty stand-ins (tests/no_rom)")
    set(TGP_GEN ${CMAKE_SOURCE_DIR}/tests/no_rom/tgp_gen.cpp)
else()
    set(TGP_GEN ${CMAKE_SOURCE_DIR}/build/gen_tgp/tgp_gen.cpp)
endif()

find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
find_package(Threads REQUIRED)

# Programs the build itself runs (Musashi's table generator and the two helpers
# of tools/recomp_m68k.py). When cross-compiling they cannot be the ones built
# here: HOST_TOOLS names the folder of a native build that has them.
set(HOST_TOOLS "" CACHE PATH "Build folder of a native build, for its generator programs (cross-compiling)")
set(MUSASHI_DIR ${NICO_ENGINE_DIR}/third_party/musashi)
set(MUSASHI_GEN ${CMAKE_BINARY_DIR}/musashi)
if(HOST_TOOLS)
    set(M68KMAKE ${HOST_TOOLS}/m68kmake)
    set(M68K_DASM ${HOST_TOOLS}/m68k_dasm)
    set(M68K_OPS ${HOST_TOOLS}/m68k_ops)
    set(HOST_TOOL_TARGETS "")
else()
    add_executable(m68kmake ${MUSASHI_DIR}/m68kmake.c)
    if(MSVC)
        target_compile_options(m68kmake PRIVATE /Od)   # the generator misbehaves when optimised by MSVC
    endif()
    set(M68KMAKE $<TARGET_FILE:m68kmake>)
endif()

# Musashi (68000 of the sound board): m68kmake generates the opcode handlers
add_custom_command(OUTPUT ${MUSASHI_GEN}/m68kops.c ${MUSASHI_GEN}/m68kops.h
    COMMAND ${CMAKE_COMMAND} -E make_directory ${MUSASHI_GEN}
    COMMAND ${M68KMAKE} ${MUSASHI_GEN} ${MUSASHI_DIR}/m68k_in.c
    DEPENDS ${M68KMAKE} ${MUSASHI_DIR}/m68k_in.c
    COMMENT "Musashi opcode handlers")

if(NOT HOST_TOOLS)
    add_executable(m68k_dasm ${NICO_ENGINE_DIR}/tools/model2/m68k_dasm.c ${MUSASHI_DIR}/m68kdasm.c)
    add_executable(m68k_ops ${NICO_ENGINE_DIR}/tools/model2/m68k_ops.c ${MUSASHI_DIR}/m68kcpu.c ${MUSASHI_DIR}/softfloat/softfloat.c ${MUSASHI_GEN}/m68kops.h)
    foreach(t m68k_dasm m68k_ops)
        target_include_directories(${t} PRIVATE ${MUSASHI_DIR} ${MUSASHI_GEN})
        # helpers the build runs once, on the way to the 68000 code: quicker to build unoptimised
        target_compile_options(${t} PRIVATE $<IF:$<C_COMPILER_ID:MSVC>,/Od,-O0>)
        if(NOT WIN32)
            target_link_libraries(${t} PRIVATE m)
        endif()
    endforeach()
    # m68k_ops.c includes the generated m68kops.c
    set_source_files_properties(${NICO_ENGINE_DIR}/tools/model2/m68k_ops.c PROPERTIES OBJECT_DEPENDS ${MUSASHI_GEN}/m68kops.c)
    set(M68K_DASM $<TARGET_FILE:m68k_dasm>)
    set(M68K_OPS $<TARGET_FILE:m68k_ops>)
endif()

# The sound program's 68000 code, recompiled to C on top of Musashi's handlers
if(VC2_NO_ROM)
    set(M68K_GEN ${CMAKE_SOURCE_DIR}/tests/no_rom/m68k_gen.c)
else()
    set(M68K_GEN_DIR ${CMAKE_BINARY_DIR}/gen_m68k)
    set(M68K_GEN ${M68K_GEN_DIR}/m68k_gen.c)
    add_custom_command(OUTPUT ${M68K_GEN}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${M68K_GEN_DIR}
        COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/recomp_m68k.py ${DATA_DIR}/sound_program.bin
                ${M68K_GEN_DIR} ${M68K_DASM} ${M68K_OPS} ${MUSASHI_GEN}/m68kops.c
        DEPENDS ${CMAKE_SOURCE_DIR}/tools/recomp_m68k.py ${CMAKE_SOURCE_DIR}/tools/model2_game.py
                ${NICO_ENGINE_DIR}/tools/model2/recomp_m68k.py ${DATA_DIR}/sound_program.bin
                ${M68K_DASM} ${M68K_OPS} ${MUSASHI_GEN}/m68kops.c
        COMMENT "Recompiling the 68000 sound program")
endif()

# The shaders (GLSL) are compiled to SPIR-V during the build by glslang, built
# here too, so no Vulkan SDK is needed: build/.../shaders/NAME.h holds each as
# an array, spv_NAME. Cross-compiling, glslang is the native build's.
set(SHADER_DIR ${CMAKE_SOURCE_DIR}/src/video/shaders)
set(SHADER_OUT ${CMAKE_BINARY_DIR}/shaders)
if(HOST_TOOLS)
    set(GLSLANG ${HOST_TOOLS}/third_party/glslang/StandAlone/glslang)
    set(GLSLANG_TARGET "")
else()
    set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
    set(ENABLE_HLSL OFF CACHE BOOL "" FORCE)
    set(ENABLE_GLSLANG_BINARIES ON CACHE BOOL "" FORCE)
    set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
    set(ENABLE_SPVREMAPPER OFF CACHE BOOL "" FORCE)
    set(SKIP_GLSLANG_INSTALL ON CACHE BOOL "" FORCE)
    add_subdirectory(third_party/glslang EXCLUDE_FROM_ALL)
    set(GLSLANG $<TARGET_FILE:glslang-standalone>)
    set(GLSLANG_TARGET glslang-standalone)
endif()
set(SHADER_HEADERS)
foreach(name poly.vert poly.frag shadow.vert shadow.frag join.vert join.frag overlay.frag backdrop.frag bloom.frag measure.frag toast.frag)
    string(REPLACE "." "_" var ${name})
    set(out ${SHADER_OUT}/${name}.h)
    add_custom_command(OUTPUT ${out}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${SHADER_OUT}
        COMMAND ${GLSLANG} -V --target-env vulkan1.3 --vn spv_${var} -o ${out} ${SHADER_DIR}/${name}
        DEPENDS ${SHADER_DIR}/${name} ${GLSLANG_TARGET}
        COMMENT "Shader ${name}")
    list(APPEND SHADER_HEADERS ${out})
endforeach()
# SCENE DRAWN: its vertex shader, and poly.frag again for it (SCENE_DRAWN 1), for its nearest depth (SCENE_DRAWN 2)
# and for that depth with the group of the face that has it (SCENE_DRAWN 3)
foreach(variant "scene.vert;scene.vert;-DSCENE_DRAWN=1" "scene.frag;poly.frag;-DSCENE_DRAWN=1" "scene_near.frag;poly.frag;-DSCENE_DRAWN=2"
                "scene_exact.frag;poly.frag;-DSCENE_DRAWN=3"
                "scene_shadow.frag;shadow.frag;-DSCENE_DRAWN=1")
    list(GET variant 0 name)
    list(GET variant 1 source)
    list(GET variant 2 define)
    string(REPLACE "." "_" var ${name})
    set(out ${SHADER_OUT}/${name}.h)
    add_custom_command(OUTPUT ${out}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${SHADER_OUT}
        COMMAND ${GLSLANG} -V --target-env vulkan1.3 ${define} --vn spv_${var} -o ${out} ${SHADER_DIR}/${source}
        DEPENDS ${SHADER_DIR}/${source} ${GLSLANG_TARGET}
        COMMENT "Shader ${name}")
    list(APPEND SHADER_HEADERS ${out})
endforeach()
add_custom_target(shaders DEPENDS ${SHADER_HEADERS})

# SDL3 (window, input, sound output), built from its source on every system
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
# the parts of SDL the game does not use (DIALOG it does: the file dialog of PLAYER 1 / 2 PICTURE)
# (Linux: nor does it need every X11 extension's development package)
foreach(sub GPU CAMERA POWER TRAY X11_XTEST X11_XSCRNSAVER)
    set(SDL_${sub} OFF CACHE BOOL "" FORCE)
endforeach()
set(SDL_DIALOG ON CACHE BOOL "" FORCE)   # (on again in a build folder made when it was off)
vc2_dep(SDL3)
FetchContent_Declare(SDL3
    URL ${SDL3_URL}
    URL_HASH ${SDL3_HASH}
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(SDL3)

# The art: Nico HD Packs, nicovc2/, copied into the game's folder (cmake/hd_pack.cmake)
include(cmake/hd_pack.cmake)

# The sound board (68000 and SCSP), compiled once for the game and for the
# tests that use it alone (sound_jukebox)
add_library(sound OBJECT
    ${NICO_MODEL2_SOUND_SOURCES}
    ${MUSASHI_DIR}/m68kcpu.c
    ${MUSASHI_DIR}/softfloat/softfloat.c
    ${MUSASHI_GEN}/m68kops.c
    ${M68K_GEN}
)
target_include_directories(sound PUBLIC ${NICO_MODEL2_INCLUDE} ${MUSASHI_DIR} ${MUSASHI_GEN})
if(NOT MSVC)
    set_source_files_properties(${MUSASHI_DIR}/m68kcpu.c ${MUSASHI_DIR}/softfloat/softfloat.c ${MUSASHI_GEN}/m68kops.c ${M68K_GEN}
        PROPERTIES COMPILE_OPTIONS -w)
endif()

# What of the kit's scene this port draws from: the models as meshes, the
# board's words from them, and the 2D planes (its own display list is in src/video)
set(VC2_SCENE_SOURCES ${NICO_ENGINE_DIR}/model2/scene/mesh.cpp ${NICO_ENGINE_DIR}/model2/scene/board_words.cpp
    ${NICO_ENGINE_DIR}/model2/scene/tile_planes.cpp ${NICO_ENGINE_DIR}/model2/scene/sky_panorama.cpp)

# The machine: everything but the program's main(), shared by the game and by
# the headless program the tests use
add_library(machine OBJECT
    ${NICO_MODEL2_BOARD_SOURCES}
    ${VC2_SCENE_SOURCES}
    ${NICO_MODEL2_WORLD_SOURCES}
    ${NICO_MODEL2_MOTION_SOURCES}
    src/runtime/wide_scenery.cpp
    src/runtime/steady_turns.cpp
    src/runtime/debug_jump.cpp
    src/video/model2_video.cpp
    src/video/frame_motion.cpp
    src/video/hud_pack.cpp
    src/scene/gpu.cpp
    ${TGP_GEN}
    ${GEN_SOURCES}
)
target_include_directories(machine PUBLIC src/runtime src/audio src/video ${NICO_MODEL2_INCLUDE} ${MUSASHI_DIR} ${MUSASHI_GEN})
target_include_directories(machine PRIVATE third_party/stb)
if(NOT MSVC)
    # third-party and generated code: their warnings are not ours to fix
    set_source_files_properties(${TGP_GEN} ${GEN_SOURCES} PROPERTIES COMPILE_OPTIONS -w)
endif()

# Warnings for our own code. The ports of MAME (model2_video.cpp; the engine's kit has the rest) keep the code as upstream has it, warnings included
# The machine as both programs run it (machine.h), and the game's window around it
# RECORDS: the totals and achievements (stats.h), their files written by the disk writer
set(VC2_STATS_SOURCES src/runtime/stats.cpp src/runtime/achievements_csv.cpp src/runtime/disk_writer.cpp)
set(VC2_MACHINE_SOURCES src/runtime/machine.cpp src/runtime/game_outputs.cpp src/video/video_host.cpp src/video/snapshot.cpp src/video/wide_scan.cpp
    ${VC2_STATS_SOURCES})
# The achievement icons (res/achievements/*.png) built into the program as byte
# arrays (achievement_icons.h): the game writes them next to
# achievements/achievements.csv (src/runtime/achievements_csv.cpp), as Lost World does
set(ICONS_DIR ${CMAKE_CURRENT_BINARY_DIR}/achievement_icons)
set(icons_h "")
foreach(icon unlocked locked)
    set(png ${CMAKE_CURRENT_SOURCE_DIR}/res/achievements/${icon}.png)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${png})
    file(READ ${png} hex HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," hex "${hex}")
    string(APPEND icons_h "static const unsigned char ICON_${icon}[] = {${hex}};\n")
endforeach()
file(CONFIGURE OUTPUT ${ICONS_DIR}/achievement_icons.h CONTENT "${icons_h}")
set(VC2_WINDOW_SOURCES
    src/runtime/sdl_front.cpp src/runtime/game_window.cpp src/runtime/gun_inputs.cpp src/runtime/bindings.cpp src/runtime/player_slots.cpp
    src/runtime/frame_pacer.cpp src/runtime/gpu_check.cpp src/runtime/raw_mice.cpp src/runtime/crosshairs.cpp src/video/vk_renderer.cpp
    src/video/wait_picture.cpp)

set(VC2_OWN_SOURCES
    src/runtime/main_game.cpp src/runtime/main_headless.cpp ${VC2_MACHINE_SOURCES} ${VC2_WINDOW_SOURCES}
    src/runtime/wide_scenery.cpp src/runtime/steady_turns.cpp src/runtime/debug_jump.cpp
    src/video/frame_motion.cpp src/video/hud_pack.cpp
    src/scene/gpu.cpp
    src/ui/frontend.cpp src/ui/splash_video.cpp src/ui/menu_music.cpp
    tests/menu_shots.cpp tests/sound_jukebox.cpp tests/player_slots_test.cpp
    tests/settings_test.cpp tests/bindings_test.cpp tests/gun_aim_test.cpp tests/gun_outputs_test.cpp tests/sound_split_test.cpp tests/picture_test.cpp tests/refresh_pace_test.cpp tests/snapshot_test.cpp tests/scene_test.cpp tests/motion_test.cpp
    tests/stats_test.cpp tests/achievements_csv_test.cpp
    tests/no_rom/i960_gen.cpp tests/no_rom/tgp_gen.cpp)
if(NOT MSVC)
    set_source_files_properties(${VC2_OWN_SOURCES} PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra;-Wshadow;-Wno-missing-field-initializers")
endif()

# The game. WIN32: a windowed program on Windows, so no console opens with it;
# main_game.cpp attaches to the console of a terminal it was started from.
add_executable(VirtuaCop2 WIN32 src/runtime/main_game.cpp ${VC2_MACHINE_SOURCES} ${VC2_WINDOW_SOURCES} src/ui/frontend.cpp src/ui/splash_video.cpp src/ui/menu_music.cpp third_party/volk/volk.c $<TARGET_OBJECTS:machine> $<TARGET_OBJECTS:sound>)
add_dependencies(VirtuaCop2 shaders)
target_compile_definitions(VirtuaCop2 PRIVATE VK_NO_PROTOTYPES)
target_include_directories(VirtuaCop2 PRIVATE $<TARGET_PROPERTY:machine,INTERFACE_INCLUDE_DIRECTORIES>
    src/ui third_party/stb third_party/minimp3 third_party/volk third_party/vulkan-headers/include ${SHADER_OUT} ${ICONS_DIR} ${NICO_ENGINE_DIR}/frame)
# volk loads the system's Vulkan library when the game starts: no SDK to link
target_link_libraries(VirtuaCop2 PRIVATE SDL3::SDL3-static Threads::Threads ${CMAKE_DL_LIBS})
# The logo's video at launch, played by Windows' media engine (src/ui/splash_video.cpp);
# without its header (older MinGW) the picture is shown instead
if(WIN32)
    # The icon (res/app.rc, made by tools/make_icon.py) is compiled in a target of
    # its own, so rc.exe gets none of the include folders and defines of the game:
    # with all of them (and a long folder path) the rc.exe of older Windows SDKs
    # (10.0.19041) stops with "fatal error RC1107: invalid usage" (Sega Rally 2's issue #9)
    add_library(VirtuaCop2_res OBJECT res/app.rc)
    target_sources(VirtuaCop2 PRIVATE $<TARGET_OBJECTS:VirtuaCop2_res>)
    target_link_libraries(VirtuaCop2 PRIVATE hid)   # GUN TEST: the devices' product names (src/runtime/raw_mice.cpp)
    target_link_libraries(VirtuaCop2 PRIVATE ws2_32)   # GUN OUTPUTS' server (src/runtime/game_outputs.cpp)
    include(CheckIncludeFileCXX)
    check_include_file_cxx(mfmediaengine.h HAVE_MFMEDIAENGINE)
    if(HAVE_MFMEDIAENGINE)
        target_compile_definitions(VirtuaCop2 PRIVATE VC2_SPLASH_VIDEO)
        target_link_libraries(VirtuaCop2 PRIVATE ole32 oleaut32 windowscodecs mfplat mfuuid)
    endif()
endif()
# hub.toml (NicoLauncher) asks for the game right where it is played from, so
# there is no second copy of it in the build folder. build.bat copies it.
option(GAME_IN_SOURCE_DIR "Link VirtuaCop2.exe into the project's folder instead of the build folder" OFF)
if(GAME_IN_SOURCE_DIR)
    set_target_properties(VirtuaCop2 PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR})
endif()

# Tests (ctest). vcop2_headless is the game without window or SDL: it runs a
# number of instructions with scripted inputs and writes state, pictures and
# sound to files. i960_harness runs the program on MAME's i960 interpreter.
# The tests that need the ROM's data compare the two.
option(VC2_TESTS "Build the test programs" ON)
if(VC2_TESTS)
    enable_testing()
    add_executable(vcop2_headless src/runtime/main_headless.cpp ${VC2_MACHINE_SOURCES} $<TARGET_OBJECTS:machine> $<TARGET_OBJECTS:sound>)
    target_include_directories(vcop2_headless PRIVATE $<TARGET_PROPERTY:machine,INTERFACE_INCLUDE_DIRECTORIES>)
    target_link_libraries(vcop2_headless PRIVATE Threads::Threads)
    target_include_directories(vcop2_headless PRIVATE ${ICONS_DIR})
    if(WIN32)
        target_link_libraries(vcop2_headless PRIVATE ws2_32)   # GUN OUTPUTS' server (--outputs-port)
    endif()

    add_executable(i960_harness ${NICO_MODEL2_REFERENCE_SOURCES})
    target_include_directories(i960_harness PRIVATE ${NICO_MODEL2_INCLUDE})
    if(NOT MSVC)
        set_source_files_properties(${NICO_ENGINE_DIR}/model2/reference/i960_core.cpp PROPERTIES COMPILE_OPTIONS -w)
    endif()

    # the PC menu's pages drawn to files, to look at them without a window:
    #   menu_shots third_party/fonts res OUT_DIR [WIDTH HEIGHT]
    add_executable(menu_shots tests/menu_shots.cpp src/ui/frontend.cpp src/ui/splash_video.cpp src/runtime/bindings.cpp ${VC2_STATS_SOURCES})
    target_include_directories(menu_shots PRIVATE src/ui third_party/stb ${ICONS_DIR})
    target_link_libraries(menu_shots PRIVATE SDL3::SDL3-static Threads::Threads)

    # the game's tunes one by one, from the sound board alone (tests/sound_jukebox.cpp)
    add_executable(sound_jukebox tests/sound_jukebox.cpp $<TARGET_OBJECTS:sound>)
    target_include_directories(sound_jukebox PRIVATE ${NICO_MODEL2_INCLUDE} ${MUSASHI_DIR} ${MUSASHI_GEN})

    # RECORDS (src/runtime/stats.cpp): stages, continues, routes and the achievements from made-up game frames
    add_executable(stats_test tests/stats_test.cpp ${VC2_STATS_SOURCES})
    target_include_directories(stats_test PRIVATE src/runtime ${ICONS_DIR})
    target_link_libraries(stats_test PRIVATE Threads::Threads)
    add_test(NAME stats COMMAND stats_test)
    # achievements/achievements.csv for PlayniteAchievements (src/runtime/achievements_csv.cpp, Lost World's)
    add_executable(achievements_csv_test tests/achievements_csv_test.cpp src/runtime/achievements_csv.cpp src/runtime/disk_writer.cpp)
    target_include_directories(achievements_csv_test PRIVATE src/runtime ${ICONS_DIR})
    target_link_libraries(achievements_csv_test PRIVATE Threads::Threads)
    add_test(NAME achievements_csv COMMAND achievements_csv_test WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

    # what a gamepad's START does: credit and start, join, or the pause (no SDL, no ROM)
    add_executable(player_slots_test tests/player_slots_test.cpp src/runtime/player_slots.cpp)
    target_include_directories(player_slots_test PRIVATE src/runtime)
    add_test(NAME player_slots COMMAND player_slots_test)

    # the players' keys: controls.ini with Sega Rally 2's names, swaps, the game's keys kept (bindings.h)
    add_executable(bindings_test tests/bindings_test.cpp src/runtime/bindings.cpp)
    target_include_directories(bindings_test PRIVATE src/runtime)
    target_link_libraries(bindings_test PRIVATE SDL3::SDL3-static)
    add_test(NAME bindings COMMAND bindings_test)

    # settings.ini written and read back (FrontendSettings, src/ui/frontend.cpp)
    add_executable(settings_test tests/settings_test.cpp src/ui/frontend.cpp src/ui/splash_video.cpp ${VC2_STATS_SOURCES})
    target_include_directories(settings_test PRIVATE src/ui third_party/stb ${ICONS_DIR})
    target_link_libraries(settings_test PRIVATE Threads::Threads)
    add_test(NAME settings COMMAND settings_test)
    # a screen position into the gun board's values, wide sides and reload (Model2Board::aim)
    add_executable(gun_aim_test tests/gun_aim_test.cpp ${NICO_ENGINE_DIR}/model2/board/model2_board.cpp ${NICO_ENGINE_DIR}/model2/board/model2_tgp.cpp ${NICO_ENGINE_DIR}/model2/board/mb86233.cpp)
    target_include_directories(gun_aim_test PRIVATE src/runtime ${NICO_MODEL2_INCLUDE} ${MUSASHI_DIR} ${MUSASHI_GEN})
    add_test(NAME gun_aim COMMAND gun_aim_test)
    # MUSIC and EFFECTS apart: which sound board each command goes to (SoundHost::route)
    add_executable(sound_split_test tests/sound_split_test.cpp $<TARGET_OBJECTS:sound>)
    target_include_directories(sound_split_test PRIVATE src/runtime ${NICO_MODEL2_INCLUDE} ${MUSASHI_DIR} ${MUSASHI_GEN})
    add_test(NAME sound_split COMMAND sound_split_test)
    # the window's sound: peaks brought down smoothly, not cut flat (src/audio/limiter.h)
    add_executable(limiter_test tests/limiter_test.cpp)
    add_test(NAME limiter COMMAND limiter_test)
    # SYNC TO MONITOR: the game by the monitor's refreshes or its own clock, against made-up monitors
    add_executable(refresh_pace_test tests/refresh_pace_test.cpp)
    target_include_directories(refresh_pace_test PRIVATE ${NICO_ENGINE_DIR}/frame)
    add_test(NAME refresh_pace COMMAND refresh_pace_test)
    # the wide HUD's corners and the MSAA samples (wide_hud.h, msaa.h)
    add_executable(picture_test tests/picture_test.cpp)
    add_test(NAME picture COMMAND picture_test)
    # GUN OUTPUTS: recoil and hits from the game's values, and the MAME network outputs' server (no ROM)
    add_executable(gun_outputs_test tests/gun_outputs_test.cpp src/runtime/game_outputs.cpp)
    target_include_directories(gun_outputs_test PRIVATE src/runtime)
    if(WIN32)
        target_link_libraries(gun_outputs_test PRIVATE ws2_32)
    endif()
    add_test(NAME gun_outputs COMMAND gun_outputs_test)
    # F9 snapshots: chunks shared from frame to frame, the ring, the file and back (no ROM)
    add_executable(snapshot_test tests/snapshot_test.cpp src/video/snapshot.cpp)
    target_include_directories(snapshot_test PRIVATE src/video)
    add_test(NAME snapshot COMMAND snapshot_test)
    # SCENE: a model's strip as a mesh, and the board's words from a mesh and an instance (no ROM)
    add_executable(scene_test tests/scene_test.cpp src/scene/gpu.cpp ${VC2_SCENE_SOURCES})
    target_include_directories(scene_test PRIVATE ${NICO_MODEL2_INCLUDE})
    add_test(NAME scene COMMAND scene_test)
    # MOTION SMOOTH: an object's motion between two lists as matrices against its polygons placed one by one (no ROM)
    add_executable(motion_test tests/motion_test.cpp src/video/frame_motion.cpp ${NICO_MODEL2_MOTION_SOURCES})
    target_include_directories(motion_test PRIVATE ${NICO_MODEL2_INCLUDE})
    add_test(NAME motion COMMAND motion_test)

    # the recompiled program against the interpreter, from the reset
    add_test(NAME boot COMMAND ${CMAKE_COMMAND}
        -DHARNESS=$<TARGET_FILE:i960_harness> -DGAME=$<TARGET_FILE:vcop2_headless>
        -DDATA=${DATA_DIR} -DOUT=${CMAKE_BINARY_DIR}/boot_test -DSTEPS=30000000
        -P ${CMAKE_SOURCE_DIR}/tests/compare_boot.cmake)
    # the recompiled sound and geometry programs against their interpreters
    add_test(NAME interpreters COMMAND ${CMAKE_COMMAND}
        -DGAME=$<TARGET_FILE:vcop2_headless>
        -DDATA=${DATA_DIR} -DOUT=${CMAKE_BINARY_DIR}/interp_test -DSTEPS=400000000
        -P ${CMAKE_SOURCE_DIR}/tests/compare_interpreters.cmake)
    # without the ROM's data both stop at once: ctest shows them as skipped, not passed
    set_tests_properties(boot interpreters PROPERTIES SKIP_REGULAR_EXPRESSION "ROM data missing: skipped")
endif()

# Seasonal branch. Removing the add-on directory restores the regular build.
option(VC2_CHRISTMAS "Include Christmas Rush in the PC menu" ON)
if(VC2_CHRISTMAS)
    include(addons/christmas/christmas.cmake OPTIONAL)
endif()
