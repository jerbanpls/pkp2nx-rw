#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
#
# usage: runtime-build-id.sh <pkp2nx-game.nso>
#
# A runtime's log says "runtime (build <id>)" but not which commit it is from.
# app/Makefile calls this after each build to keep that answer: one line
# "<id> <commit>" per build in private/runtime-builds.txt, which stays on this
# computer. <commit> is the newest one that touched anything the runtime is
# made of; "-dirty" is added if some of that is changed and not committed.
set -euo pipefail

# The first 8 bytes of the module ID, 0x40 into the NSO; the log prints the same.
build=$(od -An -v -tx1 -j 0x40 -N 8 "$1" | tr -dc '0-9a-f')
cd "$(dirname "$0")/.."
book=private/runtime-builds.txt

# What app/Makefile compiles, and what it compiles it with.
made_of=(app config include mods
         src/common src/game src/runtime
         third_party/deko3d third_party/libvpx)

commit_name() {
    local newest changed=
    newest=$(git log -1 --format=%H -- "${made_of[@]}" 2>/dev/null) || newest=
    if [ -z "$newest" ]; then
        echo unknown # no git here, or a tree without its history
        return
    fi
    git diff --quiet HEAD -- "${made_of[@]}" || changed=-dirty
    echo "$(git describe --always --abbrev=7 "$newest")$changed"
}

entry="$build $(commit_name)"

mkdir -p private
if ! { [ -f "$book" ] && grep -Fxq -- "$entry" "$book"; }; then
    printf '%s\n' "$entry" >>"$book"
fi
echo "runtime build $entry"
