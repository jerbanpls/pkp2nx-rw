#!/usr/bin/env bash
# Build just the two host tools used by pack-game.py. The upstream makefile
# builds nacptool from one C file and npdmtool with its vendored cJSON.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
URL=https://github.com/switchbrew/switch-tools
COMMIT=22756068dd0ed6ff9734c59cb4f99ebd3f62555b
SRC="$ROOT/external/switch-tools-src"
BIN="$ROOT/external/bin"

if [[ "${MSYSTEM:-}" != UCRT64 || "$(gcc -dumpmachine)" != x86_64-w64-mingw32 ]]; then
    echo "build-switch-tools: run in MSYS2 UCRT64 with its GCC installed" >&2
    exit 1
fi

mkdir -p "$BIN"
if [ ! -d "$SRC/.git" ]; then
    git init --quiet "$SRC"
    git -C "$SRC" remote add origin "$URL"
fi
if ! git -C "$SRC" cat-file -e "$COMMIT^{commit}" 2>/dev/null; then
    git -C "$SRC" fetch --quiet --depth 1 origin "$COMMIT"
fi
git -C "$SRC" checkout --quiet --force --detach "$COMMIT"
export SOURCE_DATE_EPOCH="$(git -C "$SRC" show -s --format=%ct "$COMMIT")"

work="$(mktemp -d "$BIN/.switch-tools.XXXXXX")"
trap 'rm -f "$work/npdmtool.exe" "$work/nacptool.exe"; rmdir "$work"' EXIT
flags=(-std=gnu11 -O2 -static -s -Wl,--no-insert-timestamp)
gcc "${flags[@]}" "$SRC/src/npdmtool.c" "$SRC/src/cJSON.c" -o "$work/npdmtool.exe"
gcc "${flags[@]}" "$SRC/src/nacptool.c" -o "$work/nacptool.exe"
for tool in npdmtool nacptool; do
    mv -f "$work/$tool.exe" "$BIN/$tool.exe"
    printf '%s\n' "$COMMIT" > "$BIN/$tool.exe.commit"
    echo "build-switch-tools: built $BIN/$tool.exe (${COMMIT:0:12})"
done
