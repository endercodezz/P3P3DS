cmake_minimum_required(VERSION 3.20)
project(P3P3DS VERSION 0.1.0 LANGUAGES CXX)
include(cmake/ccache.cmake)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Memory and undefined-behaviour checks for the host build and its tests, in a
# separate build directory (CI job "Sanitizers"). Linux/macOS: ASan (with
# LeakSanitizer on Linux) and UBSan, which need their runtime libraries, so
# nothing is linked statically. MinGW has no ASan runtime: UBSan in trap mode
# (an illegal instruction at the fault, no library) and libstdc++ assertions.
option(P3P_SANITIZE "Build with AddressSanitizer, LeakSanitizer and UBSan (trap-mode UBSan on MinGW)" OFF)
if(P3P_SANITIZE)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        message(FATAL_ERROR "P3P_SANITIZE needs GCC or Clang")
    endif()
    add_compile_definitions(_GLIBCXX_ASSERTIONS)
    if(MINGW)
        add_compile_options(-fsanitize=undefined -fsanitize-undefined-trap-on-error -fno-sanitize-recover=all)
    else()
        add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
        add_link_options(-fsanitize=address,undefined)
    endif()
endif()

# macOS links libc++ and libSystem dynamically: Apple's linker has no fully static mode.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT APPLE AND NOT (P3P_SANITIZE AND NOT MINGW))
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -static -static-libgcc -static-libstdc++")
endif()

# Runtime configured like the 3DS build (platform/3ds/CMakeLists.txt): no
# frontier diagnostics, events or transfer records. For host profiling of the
# shipped configuration (runner --sample) in a separate build directory; the
# tests that inspect events need the default OFF.
option(P3P_PRODUCTION_RUNTIME "Host runtime without diagnostics, as on 3DS" OFF)
if(P3P_PRODUCTION_RUNTIME)
    add_compile_definitions(PSPRECOMP_AOT_PRODUCTION_FASTPATHS=1 PSPRECOMP_NO_FRONTIER_DIAGNOSTICS=1
                            PSPRECOMP_CHAIN_NOINLINE=1 PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH=1)
    set(P3P_AOT_TRANSFER_RECORDS OFF CACHE BOOL "" FORCE)
    set(PSPRECOMP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
endif()

# Configure PSPRecomp
option(PSPRECOMP_BUILD_TESTS "Build PSPRecomp upstream tests" ON)
option(PSPRECOMP_BUILD_PROFILE_TESTS "Build PSPRecomp profile tests" OFF)
add_subdirectory(recomp/PSPRecomp)

# Target directory for generated AOT files
set(P3P_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${P3P_GENERATED_DIR}")
set(P3P_GENERATED_CPP "${P3P_GENERATED_DIR}/p3p_generated.cpp")

# Generation command using psp_recomp
set(P3P_ELF "${CMAKE_CURRENT_SOURCE_DIR}/profiles/p3p/game/eboot.elf")
# The decrypted EBOOT is local (tools/prepare_game.py). Without it (CI, a fresh
# clone) everything made from the game is left out: the AOT units, the PC
# runner and the tests that execute game code. The runtime, the tools, the
# P3P3DS Builder and the other tests still build.
if(EXISTS "${P3P_ELF}")
    set(P3P_HAVE_GAME ON)
else()
    set(P3P_HAVE_GAME OFF)
    message(STATUS "No ${P3P_ELF}: building without the game-derived targets")
endif()
set(P3P_FUNCTIONS_CSV "${CMAKE_CURRENT_SOURCE_DIR}/profiles/p3p/config/p3p_functions.csv")
find_package(Python3 COMPONENTS Interpreter REQUIRED)
set(P3P_FRONTIER_CSV "${CMAKE_CURRENT_SOURCE_DIR}/profiles/p3p/config/frontier_seeds.csv" CACHE FILEPATH
    "Managed frontier seed manifest merged into MANUAL-mode generation")
set(P3P_MERGED_CSV "${P3P_GENERATED_DIR}/frontier_functions.csv")

# AUTO: whole-.text generation from psp_analyze's global CFG, split into
# fixed-span translation units (profiles/p3p/config/aot_layout.cmake).
# MANUAL: legacy seed-manifest generation used by tools/chase_frontier.py.
set(P3P_AOT_MODE "AUTO" CACHE STRING "AOT generation mode: AUTO or MANUAL")
set_property(CACHE P3P_AOT_MODE PROPERTY STRINGS AUTO MANUAL)
set(P3P_AOT_OPT "-O2" CACHE STRING "Optimization flag for generated AOT units (GCC/Clang)")
include("${CMAKE_CURRENT_SOURCE_DIR}/profiles/p3p/config/aot_layout.cmake")

if(NOT P3P_HAVE_GAME)
    # No generated code without the EBOOT.
elseif(P3P_AOT_MODE STREQUAL "AUTO")
    set(P3P_AUTO_DIR "${P3P_GENERATED_DIR}/auto")
    # OFF drops the per-transfer rt.record_transfer diagnostics from the
    # generated code (frontier tooling then has no transfer trace).
    option(P3P_AOT_TRANSFER_RECORDS "Emit rt.record_transfer in generated AOT units" ON)
    set(P3P_RECOMP_FLAGS "")
    if(NOT P3P_AOT_TRANSFER_RECORDS)
        set(P3P_RECOMP_FLAGS "--no-transfer-records")
    endif()
    set(P3P_AUTO_SOURCES "${P3P_AUTO_DIR}/generated_registry.cpp")
    math(EXPR _p3p_last_unit "${P3P_AOT_UNIT_COUNT} - 1")
    foreach(_unit RANGE 0 ${_p3p_last_unit})
        string(LENGTH "${_unit}" _len)
        math(EXPR _pad "4 - ${_len}")
        string(REPEAT "0" ${_pad} _zeros)
        list(APPEND P3P_AUTO_SOURCES "${P3P_AUTO_DIR}/generated_unit_${_zeros}${_unit}.cpp")
    endforeach()
    add_custom_command(
        OUTPUT ${P3P_AUTO_SOURCES} "${P3P_AUTO_DIR}/generated_units.hpp"
        COMMAND psp_recomp "${P3P_ELF}" --auto "${P3P_AUTO_DIR}" "${P3P_AOT_LOAD_BASE}" "${P3P_AOT_UNIT_SPAN}" ${P3P_RECOMP_FLAGS}
                --extra-entry "${P3P_MOD_DIRECTORY_ENTRY}" --native-leaves "${CMAKE_CURRENT_SOURCE_DIR}/profiles/p3p/config/native_leaves.txt"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_aot_layout.py" "${P3P_AUTO_DIR}" "${P3P_AOT_UNIT_COUNT}" "${P3P_AOT_UNIT_SPAN}"
        DEPENDS psp_recomp "${P3P_ELF}" "${CMAKE_CURRENT_SOURCE_DIR}/profiles/p3p/config/aot_layout.cmake"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_aot_layout.py"
                "${CMAKE_CURRENT_SOURCE_DIR}/profiles/p3p/config/native_leaves.txt"
        COMMENT "Generating whole-.text P3P AOT units (${P3P_AOT_UNIT_COUNT} x ${P3P_AOT_UNIT_SPAN} bytes)..."
        VERBATIM
    )
    add_library(p3p_aot STATIC ${P3P_AUTO_SOURCES})
    target_include_directories(p3p_aot PRIVATE recomp/PSPRecomp/include "${P3P_AUTO_DIR}" profiles/p3p/config)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        separate_arguments(_p3p_aot_opt NATIVE_COMMAND "${P3P_AOT_OPT}")
        target_compile_options(p3p_aot PRIVATE ${_p3p_aot_opt})
    endif()
    target_link_libraries(p3p_aot PUBLIC psprecomp_core)
    set(P3P_AOT_LINK p3p_aot)
    set(P3P_AOT_RUNNER_SOURCES)
else()
    add_custom_command(
        OUTPUT "${P3P_GENERATED_CPP}"
        BYPRODUCTS "${P3P_MERGED_CSV}"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/chase_frontier.py" --merge "${P3P_FUNCTIONS_CSV}" "${P3P_FRONTIER_CSV}" "${P3P_MERGED_CSV}"
        COMMAND psp_recomp "${P3P_ELF}" "${P3P_MERGED_CSV}" "${P3P_GENERATED_CPP}"
        DEPENDS psp_recomp "${P3P_ELF}" "${P3P_FUNCTIONS_CSV}" "${P3P_FRONTIER_CSV}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/chase_frontier.py"
        COMMENT "Generating P3P recompiled translation units..."
        VERBATIM
    )
    set(P3P_AOT_LINK)
    set(P3P_AOT_RUNNER_SOURCES "${P3P_GENERATED_CPP}")
endif()

# Core P3P3DS Target-Agnostic Runtime & HLE Library
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/p3p3ds_sources.cmake")
add_library(p3p3ds_core ${P3P3DS_CORE_SOURCES})

target_include_directories(p3p3ds_core PUBLIC
    core/include
    recomp/PSPRecomp/include
)

# ATRAC3plus decoder, a separately licensed module (LGPL-2.1-or-later).
include("${CMAKE_CURRENT_SOURCE_DIR}/third_party/atrac3plus/atrac3plus.cmake")

target_link_libraries(p3p3ds_core PUBLIC
    psprecomp_core
)
target_link_libraries(p3p3ds_core PRIVATE p3p_atrac3plus)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(p3p3ds_core PRIVATE -Wall -Wextra)
endif()

# The runner (--ge-thread, --sample) and some tests run std::thread workers.
find_package(Threads REQUIRED)

# PC Bootstrap Runner (linked with the game's generated code)
if(P3P_HAVE_GAME)
add_executable(p3p_pc_bootstrap
    platform/pc/main.cpp
    ${P3P_AOT_RUNNER_SOURCES}
)

if(P3P_AOT_MODE STREQUAL "AUTO")
    target_compile_definitions(p3p_pc_bootstrap PRIVATE P3P_AUTO_MOD_SUPPORT=1)
endif()
target_include_directories(p3p_pc_bootstrap PRIVATE
    core/include
    recomp/PSPRecomp/include
    profiles/p3p/config
)

target_link_libraries(p3p_pc_bootstrap PRIVATE
    ${P3P_AOT_LINK}
    p3p3ds_core
    psprecomp_core
    Threads::Threads
)
if(WIN32)
    target_link_libraries(p3p_pc_bootstrap PRIVATE winmm psapi) # --sample: 1 ms timer, module list
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(p3p_pc_bootstrap PRIVATE -Wall -Wextra)
endif()
endif()

# Decoder Compatibility Verification Tool
add_executable(mnemonic_histogram experiments/p3p-analysis/mnemonic_histogram.cpp)
target_include_directories(mnemonic_histogram PRIVATE recomp/PSPRecomp/include)
target_link_libraries(mnemonic_histogram PRIVATE psprecomp_core)

add_executable(verify_p3p_decoder
    experiments/p3p-analysis/verify_decoder.cpp
)

target_include_directories(verify_p3p_decoder PRIVATE
    recomp/PSPRecomp/include
)

target_link_libraries(verify_p3p_decoder PRIVATE
    psprecomp_core
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(verify_p3p_decoder PRIVATE -Wall -Wextra)
endif()

# Focused SysMem HLE Unit Test
add_executable(test_hle_sysmem
    tests/test_hle_sysmem.cpp
)

target_include_directories(test_hle_sysmem PRIVATE
    core/include
    recomp/PSPRecomp/include
)

target_link_libraries(test_hle_sysmem PRIVATE
    p3p3ds_core
    psprecomp_core
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(test_hle_sysmem PRIVATE -Wall -Wextra)
endif()

# Focused ThreadMan HLE Unit Test
add_executable(test_hle_threadman
    tests/test_hle_threadman.cpp
)

target_include_directories(test_hle_threadman PRIVATE
    core/include
    recomp/PSPRecomp/include
)

target_link_libraries(test_hle_threadman PRIVATE
    p3p3ds_core
    psprecomp_core
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(test_hle_threadman PRIVATE -Wall -Wextra)
endif()

# CTest integration
enable_testing()

add_test(
    NAME p3p_hle_sysmem
    COMMAND test_hle_sysmem
)
set_tests_properties(p3p_hle_sysmem PROPERTIES
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
)

add_test(
    NAME p3p_hle_threadman
    COMMAND test_hle_threadman
)
set_tests_properties(p3p_hle_threadman PROPERTIES
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
)

if(P3P_HAVE_GAME)
add_test(
    NAME p3p_pc_bootstrap_smoke
    COMMAND p3p_pc_bootstrap --verify-bootstrap --max-dispatches 100000
)
set_tests_properties(p3p_pc_bootstrap_smoke PROPERTIES
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
)

add_test(
    NAME p3p_decoder_compatibility
    COMMAND verify_p3p_decoder "${P3P_ELF}"
)
set_tests_properties(p3p_decoder_compatibility PROPERTIES
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
)
endif()

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_FOUND)
    add_test(
        NAME p3p_analysis_comparison
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/experiments/p3p-analysis/compare_analysis.py"
    )
    set_tests_properties(p3p_analysis_comparison PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    )

    add_test(
        NAME p3p_prepare_game_tests
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_prepare_game.py"
    )
    set_tests_properties(p3p_prepare_game_tests PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    )
endif()

# Runner settings file and the New 3DS bottom-screen UI (#156), drawn by the CPU.
add_executable(test_bottom_ui tests/test_bottom_ui.cpp)
target_link_libraries(test_bottom_ui PRIVATE p3p3ds_core)
add_test(NAME p3p_bottom_ui COMMAND test_bottom_ui)

# --sample profiler of the PC runner (Windows only): a hang is a failure.
add_executable(test_sampler tests/test_sampler.cpp)
if(WIN32)
    target_link_libraries(test_sampler PRIVATE winmm psapi)
endif()
add_test(NAME p3p_sampler COMMAND test_sampler)
set_tests_properties(p3p_sampler PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)

# Focused dispatch, resumable setup execution and zero-valued VRAM write accounting.
add_executable(test_hle_graphics tests/test_hle_graphics.cpp)
add_executable(test_hle_umd tests/test_hle_umd.cpp)
add_executable(test_hle_audio tests/test_hle_audio.cpp)
target_link_libraries(test_hle_audio PRIVATE p3p3ds_core)
add_test(NAME p3p_hle_audio COMMAND test_hle_audio)
target_link_libraries(test_hle_umd PRIVATE p3p3ds_core)
add_test(NAME p3p_hle_umd COMMAND test_hle_umd)
target_link_libraries(test_hle_graphics PRIVATE p3p3ds_core Threads::Threads)
add_test(NAME p3p_hle_graphics COMMAND test_hle_graphics)

set_tests_properties(p3p_hle_graphics PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" SKIP_RETURN_CODE 77)
add_executable(p3p_frontier_check platform/pc/frontier_check.cpp)
target_link_libraries(p3p_frontier_check PRIVATE p3p3ds_core)
add_executable(test_frontier tests/test_frontier.cpp)
target_link_libraries(test_frontier PRIVATE p3p3ds_core)
add_test(NAME p3p_frontier_safety COMMAND test_frontier)
add_test(NAME p3p_frontier_workflow COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_chase_frontier.py")

# Interpreter vs AOT differential test (needs the local ELF).
if(P3P_HAVE_GAME AND P3P_AOT_MODE STREQUAL "AUTO")
    add_executable(test_interpreter_diff tests/test_interpreter_diff.cpp)
    target_link_libraries(test_interpreter_diff PRIVATE p3p_aot p3p3ds_core)
    add_test(NAME p3p_mod_support
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_mod_support.py"
                $<TARGET_FILE:p3p_pc_bootstrap> "${CMAKE_CURRENT_SOURCE_DIR}/build/cpk/release/p3p-cpk${CMAKE_EXECUTABLE_SUFFIX}")
    set_tests_properties(p3p_mod_support PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" SKIP_RETURN_CODE 77)
    add_test(NAME p3p_interpreter_differential COMMAND test_interpreter_diff "${P3P_ELF}")
    set_tests_properties(p3p_interpreter_differential PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" SKIP_RETURN_CODE 77)
endif()

add_executable(test_allegrex_integer tests/test_allegrex_integer.cpp)
target_link_libraries(test_allegrex_integer PRIVATE p3p3ds_core)
add_test(NAME p3p_allegrex_integer COMMAND test_allegrex_integer)

add_executable(test_threadman_sync tests/test_threadman_sync.cpp)
target_link_libraries(test_threadman_sync PRIVATE p3p3ds_core)
add_test(NAME p3p_threadman_sync COMMAND test_threadman_sync)

add_executable(test_mod_support tests/test_mod_support.cpp)
target_link_libraries(test_mod_support PRIVATE p3p3ds_core Threads::Threads)
add_test(NAME p3p_mod_validation
    COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_mod_support.py"
            $<TARGET_FILE:test_mod_support>)

add_executable(test_iofilemgr tests/test_iofilemgr.cpp)
target_link_libraries(test_iofilemgr PRIVATE p3p3ds_core Threads::Threads)
add_test(NAME p3p_iofilemgr COMMAND test_iofilemgr)
set_tests_properties(p3p_iofilemgr PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(test_guest_memory tests/test_guest_memory.cpp)
target_link_libraries(test_guest_memory PRIVATE p3p3ds_core)
add_test(NAME p3p_guest_memory COMMAND test_guest_memory)
set_tests_properties(p3p_guest_memory PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(test_modulemgr tests/test_modulemgr.cpp)
target_link_libraries(test_modulemgr PRIVATE p3p3ds_core)
add_test(NAME p3p_modulemgr COMMAND test_modulemgr)
set_tests_properties(p3p_modulemgr PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" SKIP_RETURN_CODE 77)

add_executable(test_texture_replacement tests/test_texture_replacement.cpp)
target_link_libraries(test_texture_replacement PRIVATE p3p3ds_core)
add_test(NAME p3p_texture_replacement COMMAND test_texture_replacement)

# Texture pack format round trip (#63): tools/texpack (Rust) writes packs from
# its fixtures, the runtime reader (C++) checks every texel. Needs cargo (the
# toolchain pinned in tools/texpack/rust-toolchain.toml); skipped without it.
add_executable(test_texture_pack_roundtrip tests/test_texture_pack_roundtrip.cpp)
target_link_libraries(test_texture_pack_roundtrip PRIVATE p3p3ds_core)
find_program(P3P_CARGO cargo)
if(P3P_CARGO)
    set(_texpack_out "${CMAKE_CURRENT_BINARY_DIR}/texpack_roundtrip")
    foreach(_format rgba8 auto)
        add_test(NAME p3p_texpack_build_${_format}
                 COMMAND "${P3P_CARGO}" run --quiet --release --locked -- build
                         "${CMAKE_CURRENT_SOURCE_DIR}/tools/texpack/tests/fixtures" "${_texpack_out}/${_format}" --format ${_format})
        # From tools/texpack, so cargo finds its .cargo/config.toml and rust-toolchain.toml.
        # One at a time: on a fresh runner both would install the pinned toolchain
        # through rustup at once, and rustup's downloads race (CI failure on #64).
        set_tests_properties(p3p_texpack_build_${_format} PROPERTIES
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/tools/texpack" FIXTURES_SETUP texpack_roundtrip_packs
            RESOURCE_LOCK texpack_cargo)
    endforeach()
    add_test(NAME p3p_texpack_roundtrip COMMAND test_texture_pack_roundtrip "${_texpack_out}/rgba8" "${_texpack_out}/auto")
    set_tests_properties(p3p_texpack_roundtrip PROPERTIES FIXTURES_REQUIRED texpack_roundtrip_packs)
else()
    message(STATUS "cargo not found: texture pack round trip test skipped")
endif()

add_executable(test_sascore tests/test_sascore.cpp)
target_link_libraries(test_sascore PRIVATE p3p3ds_core)
add_test(NAME p3p_sascore COMMAND test_sascore)
set_tests_properties(p3p_sascore PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" SKIP_RETURN_CODE 77)
add_executable(test_ge_renderer tests/test_ge_renderer.cpp)
target_link_libraries(test_ge_renderer PRIVATE p3p3ds_core)
add_test(NAME p3p_ge_renderer COMMAND test_ge_renderer)
# Builder (ISO -> .3dsx) pieces that run on the host and are unit-tested here.
add_library(p3p3ds_builder_core STATIC platform/pc/builder/psp_eboot.cpp platform/pc/builder/game_prep.cpp
            platform/pc/builder/update_check.cpp platform/pc/builder/save_import.cpp
            platform/pc/builder/progress_json.cpp)
target_include_directories(p3p3ds_builder_core PUBLIC platform/pc/builder profiles/p3p/config)
target_link_libraries(p3p3ds_builder_core PUBLIC p3p3ds_core)
# The Builder's version lives in one place, builder.rc (release.yml checks
# release tags against it); the update check (#67) reads it from there.
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/platform/pc/builder/builder.rc" _builder_version_line REGEX "VALUE \"FileVersion\"")
string(REGEX MATCH "[0-9]+\\.[0-9]+\\.[0-9]+" P3P3DS_BUILDER_VERSION "${_builder_version_line}")
if(NOT P3P3DS_BUILDER_VERSION)
    message(FATAL_ERROR "no FileVersion in platform/pc/builder/builder.rc")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/platform/pc/builder/builder.rc")
target_compile_definitions(p3p3ds_builder_core PRIVATE P3P3DS_BUILDER_VERSION="${P3P3DS_BUILDER_VERSION}")
# ISO -> eboot.elf for the developer setup (tools/prepare_game.py delegates to it).
# Built without game files, so a fresh checkout can prepare the ELF first.
add_executable(p3p_prepare_elf platform/pc/builder/prepare_elf_main.cpp)
target_link_libraries(p3p_prepare_elf PRIVATE p3p3ds_builder_core)
if(MINGW)
    target_link_options(p3p_prepare_elf PRIVATE -municode)
endif()
if(WIN32)
    enable_language(RC)
    add_executable(p3p3ds_builder WIN32 platform/pc/builder/builder_main.cpp platform/pc/builder/pipeline.cpp
                   platform/pc/builder/mod_tools.cpp platform/pc/builder/translation.cpp platform/pc/builder/builder.rc)
    target_link_libraries(p3p3ds_builder PRIVATE p3p3ds_builder_core p3p3ds_core comctl32 comdlg32 shell32 ole32 winhttp)
    target_compile_definitions(p3p3ds_builder PRIVATE UNICODE _UNICODE)
    if(MINGW)
        target_link_options(p3p3ds_builder PRIVATE -municode -static)
    endif()
else()
    # Console builder for Linux (statically linked like every host target above) and macOS.
    add_executable(p3p3ds_builder platform/pc/builder/builder_main.cpp platform/pc/builder/pipeline.cpp
                   platform/pc/builder/mod_tools.cpp platform/pc/builder/translation.cpp)
    target_link_libraries(p3p3ds_builder PRIVATE p3p3ds_builder_core p3p3ds_core)
endif()
set_target_properties(p3p3ds_builder PROPERTIES OUTPUT_NAME "P3P3DS-Builder")
configure_file(profiles/p3p/config/aot_layout.hpp.in generated/aot_layout.hpp @ONLY)
target_include_directories(p3p3ds_builder PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
if(WIN32)
    add_executable(test_post_owned tests/test_post_owned.cpp)
    add_test(NAME p3p_post_owned COMMAND test_post_owned)
endif()
add_executable(test_update_check tests/test_update_check.cpp)
target_link_libraries(test_update_check PRIVATE p3p3ds_builder_core)
add_test(NAME p3p_update_check COMMAND test_update_check "${P3P3DS_BUILDER_VERSION}")
add_executable(test_progress_json tests/test_progress_json.cpp)
target_link_libraries(test_progress_json PRIVATE p3p3ds_builder_core)
add_test(NAME p3p_progress_json COMMAND test_progress_json)
add_executable(test_save_import tests/test_save_import.cpp)
target_link_libraries(test_save_import PRIVATE p3p3ds_builder_core)
add_test(NAME p3p_save_import COMMAND test_save_import)
add_executable(test_translation tests/test_translation.cpp platform/pc/builder/translation.cpp platform/pc/builder/mod_tools.cpp
               platform/pc/builder/pipeline.cpp)
target_link_libraries(test_translation PRIVATE p3p3ds_builder_core p3p3ds_core)
target_include_directories(test_translation PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
add_test(NAME p3p_translation COMMAND test_translation "${CMAKE_CURRENT_BINARY_DIR}/translation_test")
add_executable(test_mod_packages tests/test_mod_packages.cpp platform/pc/builder/mod_tools.cpp platform/pc/builder/pipeline.cpp
               platform/pc/builder/translation.cpp)
target_link_libraries(test_mod_packages PRIVATE p3p3ds_builder_core p3p3ds_core)
target_include_directories(test_mod_packages PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
add_test(NAME p3p_mod_packages COMMAND test_mod_packages "${CMAKE_CURRENT_BINARY_DIR}/mod_packages_test")
add_executable(test_pipeline_compile tests/test_pipeline_compile.cpp platform/pc/builder/pipeline.cpp platform/pc/builder/mod_tools.cpp
               platform/pc/builder/translation.cpp)
target_link_libraries(test_pipeline_compile PRIVATE p3p3ds_builder_core p3p3ds_core)
target_include_directories(test_pipeline_compile PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
add_test(NAME p3p_pipeline_compile COMMAND test_pipeline_compile "${CMAKE_CURRENT_BINARY_DIR}/pipeline_compile_test")
add_executable(test_psp_eboot tests/test_psp_eboot.cpp)
target_link_libraries(test_psp_eboot PRIVATE p3p3ds_builder_core p3p3ds_core)
file(GLOB P3P_LOCAL_ISOS "${CMAKE_CURRENT_SOURCE_DIR}/*.iso")
list(LENGTH P3P_LOCAL_ISOS _iso_count)
if(_iso_count GREATER 0)
    list(GET P3P_LOCAL_ISOS 0 P3P_LOCAL_ISO)
    add_test(NAME p3p_psp_eboot COMMAND test_psp_eboot "${P3P_LOCAL_ISO}")
else()
    add_test(NAME p3p_psp_eboot COMMAND test_psp_eboot)
endif()
set_tests_properties(p3p_psp_eboot PROPERTIES SKIP_RETURN_CODE 77)
# Mods tab back end (#125): the Builder's --install-texture-pack / --install-mod
# with the real tools where they are built (p3p-texpack by the cargo tests above,
# p3p-cpk by python tools/cpk/check.py, both cargo); a missing tool's part is skipped.
set(_tool_exe "")
if(WIN32)
    set(_tool_exe ".exe")
endif()
add_test(NAME p3p_builder_profile
         COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_builder_profile.py")
add_test(NAME p3p_build_mac_script
         COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_build_mac_script.py")
add_test(NAME p3p_license_notices
         COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_license_notices.py")
add_test(NAME p3p_release_files
         COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_release_files.py")
add_test(NAME p3p_builder_mod_tools
         COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_builder_mod_tools.py"
                 --builder $<TARGET_FILE:p3p3ds_builder>
                 --texpack "${CMAKE_CURRENT_SOURCE_DIR}/build/texpack/release/p3p-texpack${_tool_exe}"
                 --cpk "${CMAKE_CURRENT_SOURCE_DIR}/build/cpk/release/p3p-cpk${_tool_exe}"
                 --scratch "${CMAKE_CURRENT_BINARY_DIR}/builder_mod_tools")
set_tests_properties(p3p_builder_mod_tools PROPERTIES SKIP_RETURN_CODE 77)
# Linux console update notice (#171): --check-update through curl against
# file:// fixtures; skipped on other hosts and without curl.
add_test(NAME p3p_builder_update_notice
         COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_builder_update_notice.py"
                 --builder $<TARGET_FILE:p3p3ds_builder> --version "${P3P3DS_BUILDER_VERSION}"
                 --scratch "${CMAKE_CURRENT_BINARY_DIR}/builder_update_notice")
set_tests_properties(p3p_builder_update_notice PROPERTIES SKIP_RETURN_CODE 77)
# --progress-json (#173) through the real Builder: every mode that needs no game
# data or devkitPro, each stdout line parsed as JSON, start ... done checked.
add_test(NAME p3p_builder_progress_json
         COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_builder_progress_json.py"
                 --builder $<TARGET_FILE:p3p3ds_builder> --version "${P3P3DS_BUILDER_VERSION}"
                 --texpack "${CMAKE_CURRENT_SOURCE_DIR}/build/texpack/release/p3p-texpack${_tool_exe}"
                 --scratch "${CMAKE_CURRENT_BINARY_DIR}/builder_progress_json")
if(P3P_CARGO)
    set_tests_properties(p3p_builder_mod_tools PROPERTIES FIXTURES_REQUIRED texpack_roundtrip_packs)
endif()
if(Python3_FOUND)
    # Native/Python parity of tools/prepare_game.py; the local-ISO case runs only with an ISO.
    set(_prepare_env "P3P_PREPARE_ELF=$<TARGET_FILE:p3p_prepare_elf>")
    if(P3P_LOCAL_ISO)
        list(APPEND _prepare_env "P3P_LOCAL_ISO=${P3P_LOCAL_ISO}")
    endif()
    set_property(TEST p3p_prepare_game_tests PROPERTY ENVIRONMENT "${_prepare_env}")
endif()
add_executable(test_vfpu_ct tests/test_vfpu_ct.cpp)
target_link_libraries(test_vfpu_ct PRIVATE psprecomp_core)
add_test(NAME p3p_vfpu_ct COMMAND test_vfpu_ct)
# VFPU sine/cosine against PSP bits (#257); the whole transcript where references/pspautotests is present.
add_executable(test_vfpu_trig tests/test_vfpu_trig.cpp)
target_link_libraries(test_vfpu_trig PRIVATE psprecomp_core)
set(_trig_transcript "${CMAKE_CURRENT_SOURCE_DIR}/references/pspautotests/tests/cpu/vfpu/exact.expected")
if(NOT EXISTS "${_trig_transcript}")
    set(_trig_transcript "")
endif()
add_test(NAME p3p_vfpu_trig COMMAND test_vfpu_trig ${_trig_transcript})
# Reciprocal, square root and arcsine against the same transcript (#264).
add_executable(test_vfpu_arith tests/test_vfpu_arith.cpp)
target_link_libraries(test_vfpu_arith PRIVATE psprecomp_core)
add_test(NAME p3p_vfpu_arith COMMAND test_vfpu_arith ${_trig_transcript})
add_executable(test_native_libc tests/test_native_libc.cpp)
target_link_libraries(test_native_libc PRIVATE p3p3ds_core)
target_include_directories(test_native_libc PRIVATE profiles/p3p/config)
add_test(NAME p3p_native_libc COMMAND test_native_libc "${P3P_ELF}")
set_tests_properties(p3p_native_libc PROPERTIES SKIP_RETURN_CODE 77)
add_executable(test_savedata tests/test_savedata.cpp)
target_link_libraries(test_savedata PRIVATE p3p3ds_core Threads::Threads)
add_test(NAME p3p_savedata COMMAND test_savedata)
add_executable(test_sfo tests/test_sfo.cpp)
target_link_libraries(test_sfo PRIVATE p3p3ds_core)
add_test(NAME p3p_sfo COMMAND test_sfo)
add_executable(test_ge_geometry tests/test_ge_geometry.cpp)
target_link_libraries(test_ge_geometry PRIVATE p3p3ds_core Threads::Threads)
add_test(NAME p3p_ge_geometry COMMAND test_ge_geometry)
# Annex B reader and luma checksum of the New 3DS mvd:STD probe (platform/3ds/mvd_probe.cpp, #198).
add_executable(test_annexb tests/test_annexb.cpp)
target_include_directories(test_annexb PRIVATE platform/3ds)
add_test(NAME p3p_annexb COMMAND test_annexb)
add_test(NAME p3p_mvd_probe_check COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_mvd_probe_check.py")
# Live step mode of the 3DS autotest: the host tool against a simulated app (#268).
add_test(NAME p3p_live_play COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_live_play.py")
# PSMF movie -> video.h264, audio.wav (ATRAC3plus), aus.csv for tools/movie_reference.py (#196).
add_executable(p3p_mpeg_dump platform/pc/mpeg_dump.cpp)
target_link_libraries(p3p_mpeg_dump PRIVATE p3p3ds_core)
add_executable(test_mpeg tests/test_mpeg.cpp)
target_link_libraries(test_mpeg PRIVATE p3p3ds_core)
target_compile_definitions(test_mpeg PRIVATE P3P_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME p3p_mpeg COMMAND test_mpeg)
add_executable(test_atrac3plus tests/test_atrac3plus.cpp)
target_link_libraries(test_atrac3plus PRIVATE p3p3ds_core p3p_atrac3plus)
target_include_directories(test_atrac3plus PRIVATE third_party/atrac3plus)
add_test(NAME p3p_atrac3plus COMMAND test_atrac3plus)
# The movie reference on pspautotests test.pmf; skipped (77) without an FFmpeg on PATH or in P3P_FFMPEG.
set(_test_pmf "${CMAKE_CURRENT_SOURCE_DIR}/references/pspautotests/tests/video/mpeg/test.pmf")
if(EXISTS "${_test_pmf}")
    add_test(NAME p3p_movie_reference
             COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/movie_reference.py" "${_test_pmf}"
                     --dumper $<TARGET_FILE:p3p_mpeg_dump> --out "${CMAKE_CURRENT_BINARY_DIR}/movie_reference_test")
    set_tests_properties(p3p_movie_reference PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
endif()
set_tests_properties(p3p_mpeg PROPERTIES SKIP_RETURN_CODE 77)
add_executable(test_misc_hle tests/test_misc_hle.cpp)
target_link_libraries(test_misc_hle PRIVATE p3p3ds_core)
add_test(NAME p3p_misc_hle COMMAND test_misc_hle)
add_executable(test_pcm_mixer tests/test_pcm_mixer.cpp)
add_test(NAME p3p_pcm_mixer COMMAND test_pcm_mixer)
add_executable(test_input tests/test_input.cpp)
target_link_libraries(test_input PRIVATE p3p3ds_core)
add_test(NAME p3p_input COMMAND test_input)
add_executable(p3p_autotest platform/pc/autotest.cpp)
target_link_libraries(p3p_autotest PRIVATE p3p3ds_core)
add_test(NAME p3p_autotest_baseline COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/run_autotests.py" --exe $<TARGET_FILE:p3p_autotest>)
set_tests_properties(p3p_autotest_baseline PROPERTIES SKIP_RETURN_CODE 77) # without references/pspautotests
add_test(NAME p3p_skills_mirror COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/sync_agent_skills.py" --check)
set_tests_properties(p3p_sascore PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
