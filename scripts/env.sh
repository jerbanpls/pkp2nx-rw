#!/usr/bin/env bash
# Source from the repository root:
#   source scripts/env.sh
# Sourced into the caller's shell, so it must not change shell options.

O2N_ROOT="${O2N_ROOT:-$(pwd)}"
export O2N_ROOT

if [ -f "$O2N_ROOT/.env" ]; then
    set -a
    # shellcheck disable=SC1091
    . "$O2N_ROOT/.env"
    set +a
fi

if [ -z "${DEVKITPRO:-}" ]; then
    for candidate in /opt/devkitpro "$HOME/devkitpro"; do
        if [ -d "$candidate" ]; then
            DEVKITPRO="$candidate"
            break
        fi
    done
fi
case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*) DEVKITPRO="$(cygpath -u "${DEVKITPRO:-C:/devkitPro}")" ;;
    *) DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}" ;;
esac
export DEVKITPRO
export DEVKITARM="$DEVKITPRO/devkitARM"
export DEVKITA64="$DEVKITPRO/devkitA64"
export PATH="$DEVKITPRO/tools/bin:$DEVKITPRO/devkitA64/bin:$PATH"
