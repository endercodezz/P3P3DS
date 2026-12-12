# ATRAC3plus decoder module: FFmpeg's decoder (LGPL-2.1-or-later), see
# README.md in this folder. Included by the PC build (CMakeLists.txt) and the
# 3DS build (platform/3ds/CMakeLists.txt); p3p3ds_core links it.
set(_at3p "${CMAKE_CURRENT_LIST_DIR}")
set(_at3p_upstream
    "${_at3p}/ffmpeg/atrac.c"
    "${_at3p}/ffmpeg/atrac3plus.c"
    "${_at3p}/ffmpeg/atrac3plusdec.c"
    "${_at3p}/ffmpeg/atrac3plusdsp.c"
)
add_library(p3p_atrac3plus STATIC
    ${_at3p_upstream}
    "${_at3p}/p3p_compat.c"
    "${_at3p}/p3p_atrac3plus.c"
)
target_include_directories(p3p_atrac3plus
    PUBLIC "${_at3p}/include"
    PRIVATE "${_at3p}/compat" "${_at3p}")
set_target_properties(p3p_atrac3plus PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    # The upstream files are compiled unchanged; their warnings stay FFmpeg's.
    set_source_files_properties(${_at3p_upstream} PROPERTIES COMPILE_OPTIONS "-w")
    set_source_files_properties("${_at3p}/p3p_compat.c" "${_at3p}/p3p_atrac3plus.c"
                                PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra")
endif()
if(NOT WIN32 OR MINGW)
    target_link_libraries(p3p_atrac3plus PRIVATE m)
endif()
