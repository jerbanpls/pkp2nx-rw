#!/usr/bin/env bash
# Build the host tool external/bin/o2n-lsfg-prep for Linux, Windows (MSYS2 UCRT64)
# or macOS. It runs the vendored lsfg-deko3d prepare step on the user's own
# Lossless.dll. The desktop app has it.
# Fetches, at pinned commits, into external/:
#   uam (PalindromicBreadLoaf fork; fincs' zlib-style license, Mesa parts MIT)
#                                          external/lsfg-uam-src, with
#                                          tools/lsfg/uam.patch
#   SPIRV-Cross (Apache-2.0)               external/lsfg-spirv-cross-src
#   DXVK's shader translator (zlib), of which Bloodframe keeps a copy without
#   the rest of DXVK                       external/lsfg-dxbc-src, with
#                                          tools/lsfg/dxbc.patch
#   the Vulkan headers (Apache-2.0 or MIT), for the translator
#                                          external/lsfg-vulkan-src
# Needs git, cmake, ninja, bison, flex, a C++20 compiler and Python 3 with mako.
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
VULKAN_URL=https://github.com/KhronosGroup/Vulkan-Headers.git
VULKAN_COMMIT=577baa05033cf1d9236b3d078ca4b3269ed87a2b
UAM_SRC="$ROOT/external/lsfg-uam-src"
SPIRV_SRC="$ROOT/external/lsfg-spirv-cross-src"
DXBC_SRC="$ROOT/external/lsfg-dxbc-src"
VULKAN_SRC="$ROOT/external/lsfg-vulkan-src"
BUILD="$ROOT/external/lsfg-prep-build"
EXE=""
case "$(uname -s)" in
    MINGW*|MSYS*) EXE=.exe BUILD="$BUILD-windows" ;;
    Darwin) export MACOSX_DEPLOYMENT_TARGET=13.0 ;;
esac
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
# The changes in a patch of tools/lsfg, once: a checkout that has them stays as it is.
change() { # <dir> <commit> <patch>
    git -C "$1" apply --reverse --check "$ROOT/tools/lsfg/$3" 2>/dev/null && return
    git -C "$1" checkout --quiet --force "$2"
    git -C "$1" apply "$ROOT/tools/lsfg/$3" || fail "tools/lsfg/$3 does not fit"
}
fetch "$UAM_URL" "$UAM_COMMIT" "$UAM_SRC"
change "$UAM_SRC" "$UAM_COMMIT" uam.patch
fetch "$SPIRV_URL" "$SPIRV_COMMIT" "$SPIRV_SRC"
fetch "$DXBC_URL" "$DXBC_COMMIT" "$DXBC_SRC"
change "$DXBC_SRC" "$DXBC_COMMIT" dxbc.patch
fetch "$VULKAN_URL" "$VULKAN_COMMIT" "$VULKAN_SRC"

# Mesa's part of uam brings its own strndup for Windows. MinGW's newer headers have one
# too, and the two do not compile together: where the system has it, Mesa's header is
# told that it was already read. (o2n-uam is built as strict C++, which hides the system's.)
if [ -n "$EXE" ] && echo '#include <string.h>' | c++ -x c++ -E - | grep -E '[ *]strndup *\(' >/dev/null; then
    export CXXFLAGS="${CXXFLAGS:-} -include string.h -DSTRNDUP_H"
fi
[ "$FORCE" = 1 ] && rm -rf "$BUILD"
cmake -S "$ROOT/tools/lsfg" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DUAM_ROOT="$UAM_SRC" -DLSFG_SPIRV_CROSS_ROOT="$SPIRV_SRC" \
    -DLSFG_DXBC_ROOT="$DXBC_SRC/thirdparty/dxbc" -DLSFG_VULKAN_ROOT="$VULKAN_SRC"
cmake --build "$BUILD"
mkdir -p "$ROOT/external/bin"
MADE="$ROOT/external/bin/o2n-lsfg-prep$EXE"
cp "$BUILD/o2n-lsfg-prep$EXE" "$MADE.tmp"
mv -f "$MADE.tmp" "$MADE"
echo "lsfg-prep: built $MADE"
