# New Nintendo 3DS build of the P3P3DS runner (.3dsx).
#
# Configure with devkitPro's toolchain file, from the repository root:
#   cmake -S platform/3ds -B build/3ds -G Ninja \
#         -DCMAKE_TOOLCHAIN_FILE=<devkitPro>/cmake/3DS.cmake -DCMAKE_BUILD_TYPE=Release
#   cmake --build build/3ds
# The host tools (psp_recomp) come from the host build (P3P_HOST_BUILD,
# default build/), and the decrypted EBOOT from profiles/p3p/game/eboot.elf;
# both stay local. The EBOOT is embedded in the .3dsx romfs because the AOT
# code is generated from exactly that file: the resulting .3dsx contains game
# code and is for personal testing only, never for distribution.
cmake_minimum_required(VERSION 3.20)
project(p3p3ds_3ds C CXX)
include("${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/ccache.cmake")

if(NOT NINTENDO_3DS)
    message(FATAL_ERROR "Configure with -DCMAKE_TOOLCHAIN_FILE=<devkitPro>/cmake/3DS.cmake")
endif()

get_filename_component(P3P_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(P3P_HOST_BUILD "${P3P_ROOT}/build" CACHE PATH "Host build directory providing psp_recomp")
set(P3P_ELF "${P3P_ROOT}/profiles/p3p/game/eboot.elf" CACHE FILEPATH "Decrypted ULUS-10512 EBOOT")
# Same flags as the P3P3DS Builder (platform/pc/builder/pipeline.cpp): GCSE and
# scheduling cost 27 % of the compile time for 0.8 % of code (docs/3DS_PLATFORM.md 8.5).
set(P3P_AOT_OPT "-Os -fno-gcse -fno-schedule-insns -fno-schedule-insns2" CACHE STRING "Optimization flags for the generated AOT units")
set(P3P_AOT_HOT_OPT "-O2 -fgcse -fschedule-insns2" CACHE STRING "Optimization flags for P3P_AOT_HOT_UNITS (profiles/p3p/config/aot_layout.cmake)")
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
# Without the local EBOOT (CI, a fresh clone) only the game-independent part is
# built: the P3P3DS runtime objects and libraries the P3P3DS Builder ships, the
# shader and the CWCheat patch list. With it, also the AOT code and the .3dsx.
if(EXISTS "${P3P_ELF}")
    set(P3P_HAVE_GAME ON)
    find_program(P3P_PSP_RECOMP NAMES psp_recomp psp_recomp.exe HINTS "${P3P_HOST_BUILD}/recomp/PSPRecomp" NO_CMAKE_FIND_ROOT_PATH REQUIRED)
else()
    set(P3P_HAVE_GAME OFF)
    message(STATUS "No ${P3P_ELF}: building the runtime without the game (no AOT code, no .3dsx)")
endif()
include("${P3P_ROOT}/profiles/p3p/config/aot_layout.cmake")
include("${P3P_ROOT}/cmake/p3p3ds_sources.cmake")

# Code size is the constraint on 3DS (docs/3DS_PLATFORM.md section 8.5): compile
# out chain counters and frontier diagnostics, keep cross-unit chains out of
# line. These change Runtime's layout, so they apply to every target.
add_compile_definitions(PSPRECOMP_AOT_PRODUCTION_FASTPATHS=1 PSPRECOMP_NO_FRONTIER_DIAGNOSTICS=1
                        PSPRECOMP_CHAIN_NOINLINE=1
                        # No PSPRECOMP_WATCH_WRITE debugging (getenv is always empty on 3DS):
                        # guest RAM stores skip the watch flag test.
                        PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH=1)

# ---- AOT generation (host tool), without per-transfer diagnostics ----------
set(GEN_DIR "${CMAKE_BINARY_DIR}/generated/auto")
set(PATCH_LIST "${CMAKE_BINARY_DIR}/generated/patches.txt")
file(MAKE_DIRECTORY "${GEN_DIR}")
# CWCheat patch list (community codes selected in profiles/p3p/config): input
# of the AOT generation and shipped with the P3P3DS Builder.
add_custom_command(
    OUTPUT "${PATCH_LIST}"
    COMMAND "${Python3_EXECUTABLE}" "${P3P_ROOT}/tools/cwcheat_patches.py" "${P3P_ROOT}/p3p/p3p-patches/ULUS10512.ini"
            "${P3P_ROOT}/profiles/p3p/config/cwcheat_patches.txt" "${PATCH_LIST}"
    DEPENDS "${P3P_ROOT}/tools/cwcheat_patches.py" "${P3P_ROOT}/p3p/p3p-patches/ULUS10512.ini"
            "${P3P_ROOT}/profiles/p3p/config/cwcheat_patches.txt"
    COMMENT "CWCheat patch list"
    VERBATIM
)
add_custom_target(p3p_patch_list ALL DEPENDS "${PATCH_LIST}")
set(AOT_SOURCES "${GEN_DIR}/generated_registry.cpp")
math(EXPR _last "${P3P_AOT_UNIT_COUNT} - 1")
foreach(_unit RANGE 0 ${_last})
    string(LENGTH "${_unit}" _len)
    math(EXPR _pad "4 - ${_len}")
    string(REPEAT "0" ${_pad} _zeros)
    list(APPEND AOT_SOURCES "${GEN_DIR}/generated_unit_${_zeros}${_unit}.cpp")
endforeach()
if(P3P_HAVE_GAME)
add_custom_command(
    OUTPUT ${AOT_SOURCES} "${GEN_DIR}/generated_units.hpp"
    COMMAND "${P3P_PSP_RECOMP}" "${P3P_ELF}" --auto "${GEN_DIR}" "${P3P_AOT_LOAD_BASE}" "${P3P_AOT_UNIT_SPAN}" "${PATCH_LIST}" --no-transfer-records
            --native-leaves "${P3P_ROOT}/profiles/p3p/config/native_leaves.txt"
    COMMAND "${Python3_EXECUTABLE}" "${P3P_ROOT}/tools/verify_aot_layout.py" "${GEN_DIR}" "${P3P_AOT_UNIT_COUNT}" "${P3P_AOT_UNIT_SPAN}"
    DEPENDS "${P3P_PSP_RECOMP}" "${P3P_ELF}" "${P3P_ROOT}/profiles/p3p/config/aot_layout.cmake" "${PATCH_LIST}"
            "${P3P_ROOT}/profiles/p3p/config/native_leaves.txt"
    COMMENT "Generating P3P AOT units for 3DS (${P3P_AOT_UNIT_COUNT} x ${P3P_AOT_UNIT_SPAN} bytes)..."
    VERBATIM
)

endif()

list(TRANSFORM PSPRECOMP_RUNTIME_SOURCES PREPEND "${P3P_ROOT}/")
list(TRANSFORM P3P3DS_CORE_SOURCES PREPEND "${P3P_ROOT}/")

add_library(psprecomp_runtime STATIC ${PSPRECOMP_RUNTIME_SOURCES})
target_include_directories(psprecomp_runtime PUBLIC "${P3P_ROOT}/recomp/PSPRecomp/include")
# Direct dispatch table covers at most 4 MiB of guest code (the EBOOT image);
# entries registered elsewhere are looked up in the hash map.
target_compile_definitions(psprecomp_runtime PRIVATE PSPRECOMP_DIRECT_WINDOW_MAX=0x400000u)

if(P3P_HAVE_GAME)
    add_library(p3p_aot STATIC ${AOT_SOURCES})
    target_include_directories(p3p_aot PRIVATE "${GEN_DIR}" "${P3P_ROOT}/profiles/p3p/config")
    target_link_libraries(p3p_aot PUBLIC psprecomp_runtime)
    separate_arguments(_aot_opt NATIVE_COMMAND "${P3P_AOT_OPT}")
    # Per file, not per target: -O2 after -Os would keep the -fno-* flags.
    set_source_files_properties(${AOT_SOURCES} PROPERTIES COMPILE_OPTIONS "${_aot_opt}")
    if(P3P_AOT_HOT_OPT AND P3P_AOT_HOT_UNITS)
        separate_arguments(_aot_hot_opt NATIVE_COMMAND "${P3P_AOT_HOT_OPT}")
        foreach(_unit IN LISTS P3P_AOT_HOT_UNITS)
            string(LENGTH "${_unit}" _len)
            math(EXPR _pad "4 - ${_len}")
            string(REPEAT "0" ${_pad} _zeros)
            set_source_files_properties("${GEN_DIR}/generated_unit_${_zeros}${_unit}.cpp"
                                        PROPERTIES COMPILE_OPTIONS "${_aot_hot_opt}")
        endforeach()
    endif()
endif()

add_library(p3p3ds_core STATIC ${P3P3DS_CORE_SOURCES})
target_include_directories(p3p3ds_core PUBLIC "${P3P_ROOT}/core/include" "${P3P_ROOT}/profiles/p3p/config")
target_link_libraries(p3p3ds_core PUBLIC psprecomp_runtime)
# ATRAC3plus decoder, a separately licensed module (LGPL-2.1-or-later).
include("${P3P_ROOT}/third_party/atrac3plus/atrac3plus.cmake")
target_link_libraries(p3p3ds_core PRIVATE p3p_atrac3plus)

execute_process(COMMAND git -C "${P3P_ROOT}" rev-parse --short HEAD
                OUTPUT_VARIABLE P3P_BUILD_ID OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
# GE renderer on the PICA200: vertex shader assembled by picasso and embedded.
ctr_add_shader_library(p3p_ge_shader "${CMAKE_CURRENT_SOURCE_DIR}/shaders/ge.v.pica" OUTPUT "${CMAKE_BINARY_DIR}/ge.shbin")
dkp_add_embedded_binary_library(p3p_ge_shader_bin p3p_ge_shader)

# Runner objects (main.o, gpu_renderer.o): linked here into the .3dsx and
# shipped prebuilt with the P3P3DS Builder (platform/pc/builder/make_release.py).
add_library(p3p3ds_objects OBJECT main.cpp gpu_renderer.cpp)
target_compile_definitions(p3p3ds_objects PRIVATE P3P3DS_BUILD_ID="${P3P_BUILD_ID}")
target_link_libraries(p3p3ds_objects PRIVATE p3p3ds_core p3p_ge_shader_bin citro3d)

if(P3P_HAVE_GAME)
    add_executable(p3p3ds $<TARGET_OBJECTS:p3p3ds_objects>)
    target_link_libraries(p3p3ds PRIVATE p3p_aot p3p3ds_core p3p_ge_shader_bin citro3d)

    # romfs: the decrypted EBOOT the AOT code was generated from.
    set(ROMFS_DIR "${CMAKE_BINARY_DIR}/romfs")
    file(MAKE_DIRECTORY "${ROMFS_DIR}")
    configure_file("${P3P_ELF}" "${ROMFS_DIR}/eboot.elf" COPYONLY)

    ctr_generate_smdh(OUTPUT "${CMAKE_BINARY_DIR}/p3p3ds.smdh"
        NAME "P3P3DS"
        DESCRIPTION "Persona 3 Portable recompilation"
        AUTHOR "enderlit aka endercodezz")
    ctr_create_3dsx(p3p3ds SMDH "${CMAKE_BINARY_DIR}/p3p3ds.smdh" ROMFS "${ROMFS_DIR}")
endif()

# mvd:STD probe (#198): reads the opening movie from the user's ISO on the SD card.
# A local build that has the FFmpeg reference of tools/movie_reference.py builds
# its luma checksums into romfs, so the probe judges the pictures on the console
# (the checksums come from the game's movie: such a .3dsx is for personal testing).
set(P3P_MVD_REFERENCE "${P3P_ROOT}/.tmp/movie-reference/P3OPMV_P3P/luma.framecrc" CACHE FILEPATH
    "luma.framecrc built into p3p_mvd_probe.3dsx when it exists (reconfigure after making it)")
add_executable(p3p_mvd_probe mvd_probe.cpp)
target_link_libraries(p3p_mvd_probe PRIVATE p3p3ds_core)
ctr_generate_smdh(OUTPUT "${CMAKE_BINARY_DIR}/p3p_mvd_probe.smdh"
    NAME "P3P3DS MVD probe"
    DESCRIPTION "Hardware H.264 decoder measurement"
    AUTHOR "enderlit aka endercodezz")
if(EXISTS "${P3P_MVD_REFERENCE}")
    set(_mvd_romfs "${CMAKE_BINARY_DIR}/mvd_probe_romfs")
    file(MAKE_DIRECTORY "${_mvd_romfs}")
    configure_file("${P3P_MVD_REFERENCE}" "${_mvd_romfs}/luma.framecrc" COPYONLY)
    message(STATUS "p3p_mvd_probe: reference built in (${P3P_MVD_REFERENCE})")
    ctr_create_3dsx(p3p_mvd_probe SMDH "${CMAKE_BINARY_DIR}/p3p_mvd_probe.smdh" ROMFS "${_mvd_romfs}")
else()
    ctr_create_3dsx(p3p_mvd_probe SMDH "${CMAKE_BINARY_DIR}/p3p_mvd_probe.smdh")
endif()
