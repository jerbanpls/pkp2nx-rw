#!/usr/bin/env bash
# Build just the two host tools used by pack-game.py. The upstream makefile
# builds nacptool from one C file and npdmtool with its vendored cJSON.
set -euo pipefail

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cd "$ROOT"
URL=https://github.com/switchbrew/switch-tools
COMMIT=22756068dd0ed6ff9734c59cb4f99ebd3f62555b
SRC="$ROOT/external/switch-tools-src"
BIN="$ROOT/external/bin"
EXE=""
extra=()
flags=(-std=gnu11 -O2)

case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*)
        if [[ "${MSYSTEM:-}" != UCRT64 || "$(gcc -dumpmachine)" != x86_64-w64-mingw32 ]]; then
            echo "build-switch-tools: run in MSYS2 UCRT64 with its GCC installed" >&2
            exit 1
        fi
        EXE=.exe
        cc=gcc
        flags+=(-static -s -Wl,--no-insert-timestamp)
        # Paths as UTF-8: the player's name can be in them.
        mkdir -p build
        windres tools/lsfg/utf8.rc -o build/tools-utf8.o
        extra=(build/tools-utf8.o)
        ;;
    Darwin)
        cc=cc
        flags+=(-arch arm64 -mmacosx-version-min=13.0)
        ;;
    *)
        cc="${CC:-cc}"
        ;;
esac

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
trap 'rm -f "$work/npdmtool$EXE" "$work/nacptool$EXE"; rmdir "$work"' EXIT
"$cc" "${flags[@]}" "$SRC/src/npdmtool.c" "$SRC/src/cJSON.c" ${extra[@]+"${extra[@]}"} -o "$work/npdmtool$EXE"
"$cc" "${flags[@]}" "$SRC/src/nacptool.c" ${extra[@]+"${extra[@]}"} -o "$work/nacptool$EXE"
for tool in npdmtool nacptool; do
    mv -f "$work/$tool$EXE" "$BIN/$tool$EXE"
    chmod +x "$BIN/$tool$EXE"
    if [ "$(uname -s)" = Darwin ] && command -v codesign >/dev/null 2>&1; then
        codesign --force --timestamp=none --sign - "$BIN/$tool$EXE"
    fi
    printf '%s\n' "$COMMIT" > "$BIN/$tool$EXE.commit"
    echo "build-switch-tools: built $BIN/$tool$EXE (${COMMIT:0:12})"
done
