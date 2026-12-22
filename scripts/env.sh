#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# The shell's settings for building. In the checkout's folder:
#   source scripts/env.sh
# It runs in your own shell: it only sets variables, and no shell options.

export O2N_ROOT="${O2N_ROOT:-$PWD}"
if [ -f "$O2N_ROOT/.env" ]; then
    set -a # everything in .env is for the programs we start, too
    # shellcheck disable=SC1091
    . "$O2N_ROOT/.env"
    set +a
fi

# devkitPro: what is set, or else where its installers put it.
if [ -z "${DEVKITPRO:-}" ] && [ -d /opt/devkitpro ]; then
    DEVKITPRO=/opt/devkitpro
elif [ -z "${DEVKITPRO:-}" ] && [ -d "$HOME/devkitpro" ]; then
    DEVKITPRO=$HOME/devkitpro
fi
case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*) DEVKITPRO=$(cygpath -u "${DEVKITPRO:-C:/devkitPro}") ;;
esac
export DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}"
export DEVKITA64="$DEVKITPRO/devkitA64" DEVKITARM="$DEVKITPRO/devkitARM"
export PATH="$DEVKITPRO/tools/bin:$DEVKITA64/bin:$PATH"
