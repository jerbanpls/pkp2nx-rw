#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# What turns a Lossless.dll into the frame generation files is built from
# third_party/lsfg-deko3d and four parts of others. This puts those four, at
# the commits we use, into external/. Both that have it build with them: the PC
# program (scripts/build-lsfg-prep.sh) and the settings app for the console.
# Files made on either are the same only if the commits are.
#   uam (PalindromicBreadLoaf fork; fincs' zlib-style license, Mesa parts MIT)
#                                          external/lsfg-uam-src, with
#                                          tools/lsfg/uam.patch
#   SPIRV-Cross (Apache-2.0)               external/lsfg-spirv-cross-src
#   DXVK's shader translator (zlib), of which Bloodframe keeps a copy without
#   the rest of DXVK                       external/lsfg-dxbc-src, with
#                                          tools/lsfg/dxbc.patch
#   the Vulkan headers (Apache-2.0 or MIT), for the translator
#                                          external/lsfg-vulkan-src
set -euo pipefail
[ $# = 0 ] || { echo "usage: $0" >&2; exit 2; }
cd "$(dirname "${BASH_SOURCE[0]}")/.."
top=$PWD

fail() { echo "lsfg-prep: $*" >&2; exit 1; }
command -v git >/dev/null 2>&1 || fail "git is required (to fetch uam and SPIRV-Cross)"

fetch() { # <folder in external> <url> <commit>
    local dir=external/$1
    if [ ! -d "$dir/.git" ]; then
        echo "lsfg-prep: cloning $2"
        mkdir -p external
        git clone --quiet "$2" "$dir"
    fi
    if [ "$(git -C "$dir" rev-parse HEAD)" != "$3" ]; then
        git -C "$dir" fetch --quiet origin
        git -C "$dir" checkout --quiet --force "$3"
    fi
}
# The changes in a patch of tools/lsfg, once: a checkout that has them stays as it is.
change() { # <folder in external> <patch>
    local dir=external/$1 patch=$top/tools/lsfg/$2
    git -C "$dir" apply --reverse --check "$patch" 2>/dev/null && return
    git -C "$dir" checkout --quiet --force HEAD
    git -C "$dir" apply "$patch" || fail "tools/lsfg/$2 does not fit"
}
fetch lsfg-uam-src https://github.com/PalindromicBreadLoaf/uam.git c0d76aa9107d67edcd35a1b717ace87ee7939c68
change lsfg-uam-src uam.patch
fetch lsfg-spirv-cross-src https://github.com/KhronosGroup/SPIRV-Cross.git ebe2aa0cd80f5eb5cd8a605da604cacf72205f3b
fetch lsfg-dxbc-src https://github.com/ducvd89/bloodframe.git 2eff8c871a7dadc59dc42afd2ebaac9b6c4def79
change lsfg-dxbc-src dxbc.patch
fetch lsfg-vulkan-src https://github.com/KhronosGroup/Vulkan-Headers.git 577baa05033cf1d9236b3d078ca4b3269ed87a2b
