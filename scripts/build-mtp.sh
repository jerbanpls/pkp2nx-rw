#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
if [[ "${MSYSTEM:-}" != UCRT64 || "$(command -v g++ || true)" != /ucrt64/bin/g++ ]]; then
    echo "build-mtp: run in MSYS2 UCRT64 with mingw-w64-ucrt-x86_64-gcc installed" >&2
    exit 1
fi

out=build/mtp
cmake -S src/mtp -B "$out" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++
cmake --build "$out"
mkdir -p external/bin
install -m 755 "$out/o2n-mtp.exe" external/bin/o2n-mtp.exe
echo "build-mtp: external/bin/o2n-mtp.exe"
