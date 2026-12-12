#!/bin/bash
# Build p3p3ds.3dsx on macOS from your own ULUS-10512 ISO.
# Needs the Xcode command line tools and devkitPro's 3ds-dev; no CMake.
# Compiles the P3P3DS Builder and its sdk/ folder (what make_release.py ships on
# Linux/Windows) with clang and devkitARM, then runs the Builder.
# Flags follow platform/3ds/CMakeLists.txt.
#
#   tools/build_mac.sh <game.iso> [build folder]     (default: build/mac)
#
# With a 3DS SD card plugged in (or SD=<folder>) it offers to copy the result
# and the ISO onto it.
set -euo pipefail

[ $# -ge 1 ] || { echo "usage: $0 <game.iso> [build folder]" >&2; exit 2; }
ISO=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
[ -f "$ISO" ] || { echo "No such ISO: $ISO" >&2; exit 1; }
ROOT=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "${2:-$ROOT/build/mac}"
OUT=$(cd "${2:-$ROOT/build/mac}" && pwd)
DKP=${DEVKITPRO:-/opt/devkitpro}
ARM=$DKP/devkitARM/bin/arm-none-eabi
[ -x "$ARM-g++" ] || { echo "devkitARM not found in $DKP (install devkitPro's 3ds-dev)" >&2; exit 1; }
JOBS=$(sysctl -n hw.ncpu)
cd "$ROOT"

# A 3DS card has a "Nintendo 3DS" folder. Asked before the build, copied after it.
SD=${SD:-}
if [ -z "$SD" ]; then
    for v in /Volumes/*; do
        if [ -d "$v/Nintendo 3DS" ]; then SD=$v; break; fi
    done
fi
if [ -n "$SD" ]; then
    printf 'Copy to the SD card "%s" when built? [y/N] ' "$SD"
    read -r answer || answer=n
    case $answer in [yY]*) ;; *) SD= ;; esac
fi

SDK=$OUT/sdk HOST=$OUT/host CTR=$OUT/ctr GEN=$OUT/gen
rm -rf "$HOST" "$CTR" "$SDK" "$GEN"
mkdir -p "$SDK/bin" "$SDK/lib" "$SDK/include" "$HOST" "$CTR" "$GEN"

# Source lists and AOT layout are read from the CMake files, so they stay in one place.
cmake_list() { sed -n "/^set($1\$/,/)/p" "$2" | sed '1d;s/#.*//;s/)//'; }
cmake_value() { sed -n "s/^set($1 \"*\([^\")]*\)\"*)\$/\1/p" profiles/p3p/config/aot_layout.cmake; }
CORE=$(cmake_list P3P3DS_CORE_SOURCES cmake/p3p3ds_sources.cmake)
RECOMP=$(cmake_list PSPRECOMP_RUNTIME_SOURCES cmake/p3p3ds_sources.cmake)
HOT=$(echo $(cmake_list P3P_AOT_HOT_UNITS profiles/p3p/config/aot_layout.cmake) | tr ' ' ';')
sed -e "s/@P3P_AOT_UNIT_COUNT@/$(cmake_value P3P_AOT_UNIT_COUNT)/" \
    -e "s/@P3P_AOT_LOAD_BASE@/$(cmake_value P3P_AOT_LOAD_BASE)/" \
    -e "s/@P3P_AOT_UNIT_SPAN@/$(cmake_value P3P_AOT_UNIT_SPAN)/" \
    -e "s/@P3P_AOT_HOT_UNITS@/$HOT/" profiles/p3p/config/aot_layout.hpp.in > "$GEN/aot_layout.hpp"
VERSION=$(sed -n 's/.*VALUE "FileVersion", "\([0-9.]*\).*/\1/p' platform/pc/builder/builder.rc)
ID=$(git rev-parse --short HEAD 2>/dev/null || echo unknown)

INC="-Icore/include -Irecomp/PSPRecomp/include -Iprofiles/p3p/config -Ithird_party/atrac3plus/include"
AT3="third_party/atrac3plus"
AT3_SRC=$(echo $AT3/src/*.cpp)

# compile <out dir> <command...>: reads source paths on stdin, one object each.
compile() {
    local dir=$1; shift
    tr -s ' \n' '\n' | sed '/^$/d' | OBJDIR=$dir xargs -P "$JOBS" -I{} sh -c \
        'src=$1; shift; "$@" -c "$src" -o "$OBJDIR/$(basename "${src%.*}").o"' _ {} "$@"
}

echo "== Builder and code generator (this Mac)"
mkdir -p "$HOST/core" "$HOST/at3" "$HOST/builder"
echo $CORE $RECOMP | compile "$HOST/core" clang++ -std=c++20 -O2 $INC
echo $AT3_SRC | compile "$HOST/at3" clang++ -std=c++20 -O2 -I$AT3/include -I$AT3/src
ar rcs "$HOST/libcore.a" "$HOST"/core/*.o "$HOST"/at3/*.o
printf '%s\n' platform/pc/builder/{builder_main,pipeline,mod_tools,psp_eboot,game_prep,update_check,save_import,progress_json}.cpp |
    compile "$HOST/builder" clang++ -std=c++20 -O2 $INC -Iplatform/pc/builder -I"$GEN" "-DP3P3DS_BUILDER_VERSION=\"$VERSION\""
clang++ "$HOST"/builder/*.o "$HOST/libcore.a" -o "$OUT/P3P3DS-Builder"
clang++ -std=c++20 -O2 $INC recomp/PSPRecomp/tools/codegen_main.cpp "$HOST/libcore.a" -o "$SDK/bin/psp_recomp"

echo "== 3DS runtime"
ARCH="-march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft"
FLAGS="$ARCH -mword-relocations -ffunction-sections -D__3DS__ -O2 -DNDEBUG -isystem $DKP/libctru/include
 -DPSPRECOMP_AOT_PRODUCTION_FASTPATHS=1 -DPSPRECOMP_NO_FRONTIER_DIAGNOSTICS=1 -DPSPRECOMP_CHAIN_NOINLINE=1
 -DPSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH=1"
mkdir -p "$CTR/core" "$CTR/recomp" "$CTR/at3"
echo $CORE | compile "$CTR/core" "$ARM-g++" $FLAGS -std=gnu++20 $INC
echo $RECOMP | compile "$CTR/recomp" "$ARM-g++" $FLAGS -std=gnu++20 $INC -DPSPRECOMP_DIRECT_WINDOW_MAX=0x400000u
echo $AT3_SRC | compile "$CTR/at3" "$ARM-g++" $FLAGS -std=gnu++20 -I$AT3/include -I$AT3/src
"$ARM-gcc-ar" rcs "$SDK/lib/libp3p3ds_core.a" "$CTR"/core/*.o
"$ARM-gcc-ar" rcs "$SDK/lib/libpsprecomp_runtime.a" "$CTR"/recomp/*.o
"$ARM-gcc-ar" rcs "$SDK/lib/libp3p_atrac3plus.a" "$CTR"/at3/*.o

"$DKP/tools/bin/picasso" -o "$CTR/ge.shbin" platform/3ds/shaders/ge.v.pica
"$DKP/tools/bin/bin2s" -a 4 -H "$CTR/ge_shbin.h" "$CTR/ge.shbin" > "$CTR/ge_shbin.s"
"$ARM-gcc" $ARCH -x assembler-with-cpp -c "$CTR/ge_shbin.s" -o "$SDK/lib/ge_shbin.o"
printf '%s\n' platform/3ds/{main,gpu_renderer}.cpp |
    compile "$SDK/lib" "$ARM-g++" $FLAGS -std=gnu++20 $INC -I"$CTR" "-DP3P3DS_BUILD_ID=\"$ID\""

cp -R recomp/PSPRecomp/include/psprecomp "$SDK/include/"
python3 tools/cwcheat_patches.py p3p/p3p-patches/ULUS10512.ini profiles/p3p/config/cwcheat_patches.txt "$SDK/patches.txt"
echo "$VERSION $ID" > "$SDK/VERSION"

echo "== Building the game"
rm -rf "$GEN"
"$OUT/P3P3DS-Builder" --iso "$ISO" --devkitpro "$DKP" --jobs "$JOBS" --no-update-check
ls -l "$OUT/output/p3p3ds.3dsx"

if [ -n "$SD" ]; then
    echo "== Copying to $SD"
    mkdir -p "$SD/3ds" "$SD/p3p3ds"
    cp -X "$OUT/output/p3p3ds.3dsx" "$SD/3ds/"
    if compgen -G "$SD/p3p3ds/*.[iI][sS][oO]" > /dev/null; then
        echo "p3p3ds/ already has an ISO, left as it is."
    else
        # Under another name until complete, so a cut-off copy is never taken for the game.
        cp -X "$ISO" "$SD/p3p3ds/iso.part"
        mv "$SD/p3p3ds/iso.part" "$SD/p3p3ds/$(basename "$ISO")"
    fi
    sync
    echo "Done. Eject the card before pulling it out."
fi
