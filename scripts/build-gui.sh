#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# Builds the desktop app (src/gui) and its resources into build/gui/.
# ASAN=1 builds it with AddressSanitizer for checks.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
exe=pkp2nx-gui
system_sdl2=${O2N_GUI_SYSTEM_SDL2-}
cmake_args=()
case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*)
        exe+=.exe
        if [ -z "$system_sdl2" ]; then
            if command -v pkg-config >/dev/null && pkg-config --exists sdl2; then
                system_sdl2=ON
            else
                system_sdl2=OFF
            fi
        fi
        ;;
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
./scripts/fetch-borealis.sh ${fetch_args[@]+"${fetch_args[@]}"} >/dev/null
for part in pfd fonts; do
    "./scripts/fetch-$part.sh" >/dev/null
done
out=build/gui build_type=Release

if [ "${ASAN:-0}" = 1 ]; then
    out=build/gui-asan
    build_type=Debug
    asan="-fsanitize=address -fno-omit-frame-pointer"
    cmake_args+=(-DCMAKE_C_FLAGS="$asan" -DCMAKE_CXX_FLAGS="$asan"
        -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address")
fi
cmake -S src/gui -B "$out" -G Ninja -DCMAKE_BUILD_TYPE="$build_type" \
    -DO2N_GUI_SYSTEM_SDL2="$system_sdl2" \
    ${cmake_args[@]+"${cmake_args[@]}"} >/dev/null
ninja -C "$out" pkp2nx-gui
echo "build-gui: $out/$exe"
