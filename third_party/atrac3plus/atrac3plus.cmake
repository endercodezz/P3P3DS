# ATRAC3plus decoder module: a C++ port of FFmpeg's decoder
# (LGPL-2.1-or-later), see README.md in this folder. Included by the PC build
# (CMakeLists.txt) and the 3DS build (platform/3ds/CMakeLists.txt);
# p3p3ds_core links it. Public interface: include/p3p3ds/atrac3plus.hpp.
set(_at3p "${CMAKE_CURRENT_LIST_DIR}")
add_library(p3p_atrac3plus STATIC
    "${_at3p}/src/atrac.cpp"
    "${_at3p}/src/decoder.cpp"
    "${_at3p}/src/dsp.cpp"
    "${_at3p}/src/imdct.cpp"
    "${_at3p}/src/unpack.cpp"
)
target_include_directories(p3p_atrac3plus
    PUBLIC "${_at3p}/include"
    PRIVATE "${_at3p}/src")
target_compile_features(p3p_atrac3plus PUBLIC cxx_std_20)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(p3p_atrac3plus PRIVATE -Wall -Wextra)
endif()
