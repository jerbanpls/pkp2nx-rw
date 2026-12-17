#!/usr/bin/env bash
# Clones borealis (xfangfang's fork, Apache 2.0), the settings app's UI
# library, to external/borealis at a fixed commit. bootstrap.sh runs it.
# Pass --with-sdl2 to also fetch the pinned SDL2 submodule.
set -euo pipefail
if [ "$#" -gt 1 ] || { [ "$#" -eq 1 ] && [ "$1" != --with-sdl2 ]; }; then
    echo "usage: $0 [--with-sdl2]" >&2
    exit 2
fi
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
URL=https://github.com/xfangfang/borealis
COMMIT=a130966b0f8069f38397ccde5c14b0e9d64ae63e
DIR="$ROOT/external/borealis"
if [ ! -d "$DIR/.git" ]; then
    mkdir -p "$ROOT/external"
    git clone --quiet "$URL" "$DIR"
fi
if [ "$(git -C "$DIR" rev-parse HEAD 2>/dev/null)" != "$COMMIT" ]; then
    git -C "$DIR" fetch --quiet origin "$COMMIT" 2>/dev/null || git -C "$DIR" fetch --quiet origin
    git -C "$DIR" checkout --quiet --force "$COMMIT"
fi
if [ "${1:-}" = --with-sdl2 ]; then
    git -C "$DIR" submodule update --init --depth 1 library/lib/extern/SDL
fi
echo "  borealis:  $(git -C "$DIR" rev-parse --short HEAD) (external/borealis)"
