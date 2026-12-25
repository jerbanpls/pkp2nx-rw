#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# Builds external/bin/o2n-mtp.exe, which copies to the console over USB on Windows (src/mtp).
# For the UCRT64 shell of MSYS2, with its GCC (mingw-w64-ucrt-x86_64-gcc), CMake and Ninja.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

# Another MinGW would make a program for another C library than the other tools have.
if [ "${MSYSTEM:-}" != UCRT64 ] || [ "$(type -P g++)" != /ucrt64/bin/g++ ]; then
    echo "build-mtp: this needs MSYS2's UCRT64 shell with mingw-w64-ucrt-x86_64-gcc" >&2
    exit 1
fi

cmake -G Ninja -S src/mtp -B build/mtp -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++
./scripts/ninja.sh -C build/mtp
install -D -m 755 build/mtp/o2n-mtp.exe external/bin/o2n-mtp.exe
echo "build-mtp: external/bin/o2n-mtp.exe is ready"
