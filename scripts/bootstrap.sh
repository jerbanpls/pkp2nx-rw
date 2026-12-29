#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# The first command in a new checkout: looks whether everything needed is
# installed, gets and builds the rest, and builds PKP2NX. Fine to run again.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
# shellcheck source=scripts/env.sh
. scripts/env.sh

warn() { echo "  warning: $*" >&2; }
fail() {
    echo "bootstrap: $*" >&2
    exit 1
}
heading() { echo "== $* =="; }
installed() { command -v "$1" >/dev/null 2>&1; }

system="$(uname -s)"
case "$system" in
    MINGW*|MSYS*|CYGWIN*) windows=yes exe=.exe ;;
    *) windows=no exe="" ;;
esac

heading PKP2NX bootstrap

# --- devkitPro ---
[ -d "$DEVKITPRO" ] ||
    fail "devkitPro not found at $DEVKITPRO (set DEVKITPRO to the installation directory)"
part() { # <-x|-d|-f> <path in devkitPro> <what to say without it>
    test "$1" "$DEVKITPRO/$2" || fail "$3"
}
gcc="devkitA64/bin/aarch64-none-elf-gcc$exe"
part -x "$gcc" "devkitA64 not found under $DEVKITPRO"
part -d libnx "libnx not found under $DEVKITPRO"
# The group switch-dev brings both: the runtime draws with deko3d, and its own
# shaders go through uam.
part -f libnx/lib/libdeko3d.a \
    "deko3d not found under $DEVKITPRO/libnx (install the devkitPro package deko3d)"
part -x "tools/bin/uam$exe" \
    "uam not found under $DEVKITPRO/tools/bin (install the devkitPro package uam)"
# For borealis on the console. The PC's own glm is of no use to this compiler.
part -f portlibs/switch/include/glm/vec2.hpp \
    "glm not found under $DEVKITPRO/portlibs/switch (install the devkitPro package switch-glm)"
# The runtime unpacks shaders with it.
part -f portlibs/switch/lib/libzstd.a \
    "zstd not found under $DEVKITPRO/portlibs/switch (install the devkitPro package switch-libzstd)"
printf '  %-10s %s\n' devkitA64: "$("$DEVKITPRO/$gcc" -dumpversion)" libnx: "$DEVKITPRO/libnx"

# --- the PC's programs ---
# cmake and ninja: the settings app, and for the shader compiler in it bison, flex and mako.
# patch: our changes to deko3d.
for program in make git cc cmake ninja bison flex python3 patch; do
    installed "$program" || fail "missing host tool: $program"
done
python3 -c 'import mako' 2>/dev/null || fail "missing Python package: mako"

# --- what we fetch and build ---
./scripts/fetch-borealis.sh || fail "could not fetch borealis (the settings app's UI library)"
./scripts/fetch-lsfg-prep.sh || fail "could not fetch what makes the frame generation files"
if [ ! -f .env ]; then
    cp .env.example .env
    echo "  note: .env is new; put the place of your keys and your console's address there"
fi
if [ "$system" = Linux ] || [ "$windows" = yes ]; then
    ./scripts/build-hacbrewpack.sh ||
        warn "hacBrewPack was not built; 'make game' will not work"
fi

lacking=()
for program in dotnet meson; do
    installed "$program" || lacking+=("$program")
done
if [ "${#lacking[@]}" -gt 0 ]; then
    echo "  note: missing ${lacking[*]}; 'make shader-tools' (shader packs) needs them"
fi

if [ -d .git ]; then
    git config core.hooksPath .githooks
fi

heading checks
make check-public
# Before the runtime: its present upscalers' shaders need our uam. It can do
# without, but then has these upscalers off.
./scripts/build-shader-tools.sh --uam-only ||
    warn "Ounce2NX's uam was not built: the runtime keeps its present upscalers off until 'make shader-tools' and 'make'"
make app

cat <<'EOF'

bootstrap: done.
  source scripts/env.sh
  make shader-tools
  make gui
  make game PROFILE=games/<folder>
EOF
