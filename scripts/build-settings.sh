#!/usr/bin/env bash
# Builds the settings app (src/settings, borealis) with CMake and Ninja.
#
#   scripts/build-settings.sh switch    build/PKP2NX.nro (make runs this)
#   scripts/build-settings.sh desktop   build/settings-desktop/o2n-settings
#                                       (PKP2NX.exe on Windows)
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
target=${1:-switch}
if [ ! -f external/borealis/library/CMakeLists.txt ]; then
    if [ "$target" = desktop ]; then
        "$ROOT/scripts/fetch-borealis.sh" >/dev/null
    else
        echo "build-settings: external/borealis is missing; run ./scripts/bootstrap.sh" >&2
        exit 1
    fi
fi
for tool in cmake ninja; do
    command -v "$tool" >/dev/null 2>&1 || { echo "build-settings: missing $tool" >&2; exit 1; }
done
case "$target" in
switch)
    # shellcheck disable=SC1091
    source scripts/env.sh
    out=app/build/settings-ui
    if [ ! -f "$out/build.ninja" ]; then
        cmake -S src/settings -B "$out" -G Ninja -DPLATFORM_SWITCH=ON \
            -DCMAKE_BUILD_TYPE=Release >/dev/null
    fi
    ninja -C "$out" o2n_settings_nro
    mkdir -p build
    cp "$out/PKP2NX.nro" build/PKP2NX.nro
    if [ -f private/swupd/swupd_key.h ]; then
        cp "$out/PKP2NX-Rescue.nro" build/PKP2NX-Rescue.nro
    fi
    ;;
desktop)
    out=build/settings-desktop
    exe=o2n-settings
    asan_default=1
    case "$(uname -s)" in
        MINGW*|MSYS*|CYGWIN*)
            exe=PKP2NX.exe
            asan_default=0
            ;;
    esac
    asan=
    link_flags=
    if [ "${ASAN:-$asan_default}" = 1 ]; then
        asan="-fsanitize=address -fno-omit-frame-pointer"
        link_flags="-fsanitize=address"
    fi
    cmake -S src/settings -B "$out" -G Ninja -DPLATFORM_DESKTOP=ON -DPLATFORM_SWITCH=OFF \
        -DCMAKE_BUILD_TYPE=Debug -DCMAKE_C_FLAGS="$asan" -DCMAKE_CXX_FLAGS="$asan" \
        -DCMAKE_EXE_LINKER_FLAGS="$link_flags" >/dev/null
    ninja -C "$out" o2n-settings
    echo "build-settings: $out/$exe"
    ;;
*)
    echo "build-settings: switch or desktop" >&2
    exit 2
    ;;
esac
