#!/usr/bin/env bash
# Build the host tool external/bin/o2n-lsfg-prep for Linux, Windows (MSYS2 UCRT64)
# or macOS. It runs the vendored lsfg-deko3d prepare step on the user's own
# Lossless.dll. The desktop app has it.
# scripts/fetch-lsfg-prep.sh gets the sources of others that it is built with.
# Needs git, cmake, ninja, bison, flex, a C++20 compiler and Python 3 with mako.
# Pass --force to reconfigure from scratch.
set -euo pipefail

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cd "$ROOT"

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
need cmake "to build"
need ninja "to build"
for program in bison flex python3; do
    need "$program" "to build uam"
done
python3 -c 'import mako' 2>/dev/null || fail "Python's mako is required (to build uam)"

./scripts/fetch-lsfg-prep.sh

# Mesa's part of uam brings its own strndup for Windows. MinGW's newer headers have one
# too, and the two do not compile together: where the system has it, Mesa's header is
# told that it was already read. (o2n-uam is built as strict C++, which hides the system's.)
if [ -n "$EXE" ] && echo '#include <string.h>' | c++ -x c++ -E - | grep -E '[ *]strndup *\(' >/dev/null; then
    export CXXFLAGS="${CXXFLAGS:-} -include string.h -DSTRNDUP_H"
fi
[ "$FORCE" = 1 ] && rm -rf "$BUILD"
cmake -S "$ROOT/tools/lsfg" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$BUILD"
mkdir -p "$ROOT/external/bin"
MADE="$ROOT/external/bin/o2n-lsfg-prep$EXE"
cp "$BUILD/o2n-lsfg-prep$EXE" "$MADE.tmp"
mv -f "$MADE.tmp" "$MADE"
echo "lsfg-prep: built $MADE"
