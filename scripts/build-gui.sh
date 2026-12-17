#!/usr/bin/env bash
# Builds the desktop app (src/gui) into build/gui/: ounce2nx-gui and its
# resources folder. Needs cmake, ninja, a C++17 compiler and SDL2 (Linux:
# the system's). ASAN=1 builds it with AddressSanitizer for checks.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
system_sdl2=${O2N_GUI_SYSTEM_SDL2-}
cmake_args=()
case "$(uname -s)" in
    Linux) system_sdl2=${system_sdl2:-ON} ;;
    Darwin)
        system_sdl2=${system_sdl2:-OFF}
        cmake_args+=(-DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0)
        ;;
    *) system_sdl2=${system_sdl2:-OFF} ;;
esac
fetch_args=()
case "$(printf '%s' "$system_sdl2" | tr '[:lower:]' '[:upper:]')" in
    ON|TRUE|YES|Y|1) system_sdl2=ON ;;
    OFF|FALSE|NO|N|0)
        system_sdl2=OFF
        fetch_args+=(--with-sdl2)
        cmake_args+=(-DSDL_AUDIO=OFF)
        ;;
    *) echo "build-gui: O2N_GUI_SYSTEM_SDL2 must be ON or OFF" >&2; exit 2 ;;
esac
"$ROOT/scripts/fetch-borealis.sh" "${fetch_args[@]}" >/dev/null
"$ROOT/scripts/fetch-pfd.sh" >/dev/null
"$ROOT/scripts/fetch-fonts.sh" >/dev/null
out=build/gui
build_type=Release
if [ "${ASAN:-0}" = 1 ]; then
    out=build/gui-asan
    build_type=Debug
    asan="-fsanitize=address -fno-omit-frame-pointer"
    cmake_args+=(-DCMAKE_C_FLAGS="$asan" -DCMAKE_CXX_FLAGS="$asan"
        -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address")
fi
cmake -S src/gui -B "$out" -G Ninja -DCMAKE_BUILD_TYPE="$build_type" \
    -DO2N_GUI_SYSTEM_SDL2="$system_sdl2" "${cmake_args[@]}" >/dev/null
ninja -C "$out" ounce2nx-gui
echo "build-gui: $out/ounce2nx-gui"
