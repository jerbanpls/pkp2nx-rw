#!/usr/bin/env bash
# Build the host tool external/bin/o2n-lsfg-prep (never part of the repository).
# It runs the vendored lsfg-deko3d prepare step on the user's own Lossless.dll.
# Fetches, at pinned commits, into external/:
#   uam (PalindromicBreadLoaf fork, MIT)   external/lsfg-uam-src, with
#                                          tools/lsfg/uam.patch
#   SPIRV-Cross (Apache-2.0)               external/lsfg-spirv-cross-src
#   DXVK's shader translator (zlib), of which Bloodframe keeps a copy without
#   the rest of DXVK                       external/lsfg-dxbc-src
# Needs git, cmake, ninja, bison, flex, a C++20 compiler, Python 3 with mako and
# the Vulkan headers.
# Pass --force to reconfigure from scratch.
set -euo pipefail

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cd "$ROOT"

UAM_URL=https://github.com/PalindromicBreadLoaf/uam.git
UAM_COMMIT=c0d76aa9107d67edcd35a1b717ace87ee7939c68
SPIRV_URL=https://github.com/KhronosGroup/SPIRV-Cross.git
SPIRV_COMMIT=ebe2aa0cd80f5eb5cd8a605da604cacf72205f3b
DXBC_URL=https://github.com/ducvd89/bloodframe.git
DXBC_COMMIT=2eff8c871a7dadc59dc42afd2ebaac9b6c4def79
UAM_SRC="$ROOT/external/lsfg-uam-src"
SPIRV_SRC="$ROOT/external/lsfg-spirv-cross-src"
DXBC_SRC="$ROOT/external/lsfg-dxbc-src"
BUILD="$ROOT/external/lsfg-prep-build"
FORCE=0
for a in "$@"; do
    case "$a" in
        --force) FORCE=1 ;;
        *) echo "usage: $0 [--force]" >&2; exit 2 ;;
    esac
done

fail() { echo "lsfg-prep: $*" >&2; exit 1; }
need() { command -v "$1" >/dev/null 2>&1 || fail "$1 is required ($2)"; }
need git "to fetch uam and SPIRV-Cross"
need cmake "to build"
need ninja "to build"
for program in bison flex python3; do
    need "$program" "to build uam"
done
python3 -c 'import mako' 2>/dev/null || fail "Python's mako is required (to build uam)"
echo '#include <vulkan/vulkan.h>' | "${CXX:-c++}" -E -x c++ - >/dev/null 2>&1 ||
    fail "the Vulkan headers are required (to build the shader translator)"

fetch() { # <url> <commit> <dir>
    if [ ! -d "$3/.git" ]; then
        echo "lsfg-prep: cloning $1"
        git clone --quiet "$1" "$3"
    fi
    if [ "$(git -C "$3" rev-parse HEAD)" != "$2" ]; then
        git -C "$3" fetch --quiet origin
        git -C "$3" checkout --quiet --force "$2"
    fi
}
# The changes in tools/lsfg/uam.patch, once: a checkout that has them stays as it is.
patch_uam() {
    git -C "$UAM_SRC" apply --reverse --check "$ROOT/tools/lsfg/uam.patch" 2>/dev/null && return
    git -C "$UAM_SRC" checkout --quiet --force "$UAM_COMMIT"
    git -C "$UAM_SRC" apply "$ROOT/tools/lsfg/uam.patch" || fail "tools/lsfg/uam.patch does not fit"
}
fetch "$UAM_URL" "$UAM_COMMIT" "$UAM_SRC"
patch_uam
fetch "$SPIRV_URL" "$SPIRV_COMMIT" "$SPIRV_SRC"
fetch "$DXBC_URL" "$DXBC_COMMIT" "$DXBC_SRC"

[ "$FORCE" = 1 ] && rm -rf "$BUILD"
cmake -S "$ROOT/tools/lsfg" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DUAM_ROOT="$UAM_SRC" -DLSFG_SPIRV_CROSS_ROOT="$SPIRV_SRC" \
    -DLSFG_DXBC_ROOT="$DXBC_SRC/thirdparty/dxbc"
cmake --build "$BUILD"
mkdir -p "$ROOT/external/bin"
cp "$BUILD/o2n-lsfg-prep" "$ROOT/external/bin/o2n-lsfg-prep.tmp"
mv -f "$ROOT/external/bin/o2n-lsfg-prep.tmp" "$ROOT/external/bin/o2n-lsfg-prep"
echo "lsfg-prep: built $ROOT/external/bin/o2n-lsfg-prep"
