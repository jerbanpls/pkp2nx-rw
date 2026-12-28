#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# Our two apps draw with borealis, in xfangfang's version (Apache-2.0). This
# puts the commit we use into external/borealis, and with --with-sdl2 also the
# SDL2 that borealis brings, for desktop builds without a system SDL2.
set -euo pipefail
case "$#:${1:-}" in
    0:) sdl2=no ;;
    1:--with-sdl2) sdl2=yes ;;
    *) echo "usage: $0 [--with-sdl2]" >&2; exit 2 ;;
esac
cd "$(dirname "${BASH_SOURCE[0]}")/.."
commit=a130966b0f8069f38397ccde5c14b0e9d64ae63e
borealis() { git -C external/borealis "$@"; }

if [ ! -d external/borealis/.git ]; then
    mkdir -p external
    git clone --quiet https://github.com/xfangfang/borealis external/borealis
fi
if [ "$(borealis rev-parse HEAD 2>/dev/null)" != "$commit" ]; then
    # Not every git server hands out a single commit; then all of it.
    borealis fetch --quiet origin "$commit" 2>/dev/null || borealis fetch --quiet origin
    borealis checkout --quiet --force "$commit"
fi
# Our correction: a line never begins with the space it was broken at.
fix=$PWD/scripts/borealis-line-breaks.patch
borealis apply --reverse --check "$fix" 2>/dev/null || borealis apply "$fix"
if [ "$sdl2" = yes ]; then
    borealis submodule update --init --depth 1 library/lib/extern/SDL
fi
echo "  borealis:  $(borealis rev-parse --short HEAD) (external/borealis)"
