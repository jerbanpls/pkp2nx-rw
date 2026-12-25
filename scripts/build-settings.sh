#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# Builds the apps of src/settings: for the console (the default; make does it),
#
#   scripts/build-settings.sh switch     build/PKP2NX.nro and build/PKP2NX-Rescue.nro
#
# or in a window on this computer, to try the settings app without a console:
#
#   scripts/build-settings.sh desktop    build/settings-desktop/o2n-settings
#                                        (on Windows PKP2NX.exe)
#
# FAST_DEV=1 builds the console's sooner, less optimized, into build/fast-dev/ (make fast-dev).
# On Linux and macOS the desktop one has AddressSanitizer in it; ASAN=0 or
# ASAN=1 decides otherwise.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

fail() {
    echo "build-settings: $2" >&2
    exit "$1"
}
build() { # <build folder> <target> [cmake options...]: without options as configured before
    if [ $# -gt 2 ]; then
        cmake -S src/settings -B "$1" -G Ninja "${@:3}" >/dev/null
    fi
    ./scripts/ninja.sh -C "$1" "$2"
}

for_switch() {
    local out=app/build/settings-ui to=build type=(-DCMAKE_BUILD_TYPE=Release) app
    if [ "${FAST_DEV:-}" = 1 ]; then
        out=app/build/settings-fast-dev to=build/fast-dev
        type=(-DCMAKE_BUILD_TYPE=FastDev "-DCMAKE_C_FLAGS_FASTDEV=-O1 -DNDEBUG" "-DCMAKE_CXX_FLAGS_FASTDEV=-O1 -DNDEBUG")
    fi
    # shellcheck source=scripts/env.sh
    . scripts/env.sh
    if [ -f "$out/build.ninja" ]; then
        build "$out" o2n_settings_nro
    else
        build "$out" o2n_settings_nro -DPLATFORM_SWITCH=ON "${type[@]}"
    fi
    mkdir -p "$to"
    for app in PKP2NX.nro PKP2NX-Rescue.nro; do
        cp "$out/$app" "$to/$app"
    done
}

for_desktop() {
    local out=build/settings-desktop name=o2n-settings sanitize=1 compile="" link=""
    case "$(uname -s)" in
        MINGW*|MSYS*|CYGWIN*) name=PKP2NX.exe sanitize=0 ;;
    esac
    if [ "${ASAN:-$sanitize}" = 1 ]; then
        link=-fsanitize=address
        compile="$link -fno-omit-frame-pointer"
    fi
    build "$out" o2n-settings -DPLATFORM_DESKTOP=ON -DPLATFORM_SWITCH=OFF -DCMAKE_BUILD_TYPE=Debug \
        -DCMAKE_C_FLAGS="$compile" -DCMAKE_CXX_FLAGS="$compile" -DCMAKE_EXE_LINKER_FLAGS="$link"
    echo "build-settings: $out/$name"
}

kind=${1:-switch}
case "$kind" in switch|desktop) ;; *) fail 2 "switch or desktop" ;; esac
if [ ! -f external/borealis/library/CMakeLists.txt ]; then
    # The console build is a step of make, which does not download anything.
    [ "$kind" = desktop ] || fail 1 "external/borealis is missing; run ./scripts/bootstrap.sh"
    ./scripts/fetch-borealis.sh >/dev/null
fi
for program in cmake ninja; do
    command -v "$program" >/dev/null 2>&1 || fail 1 "missing $program"
done
"for_$kind"
