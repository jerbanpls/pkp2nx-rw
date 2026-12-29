#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# The console's part of a release, for release.yml: builds the runtime and the
# two apps, refuses what must not be released, and puts what the desktop jobs
# need into a folder. Runs in devkitPro's container.
set -euo pipefail
[ $# = 1 ] || { echo "usage: $0 OUT" >&2; exit 2; }
cd "$(dirname "${BASH_SOURCE[0]}")/.."
mkdir -p "$1"
out=$(cd "$1" && pwd)
elf=build/pkp2nx-game.elf
newlib=$DEVKITPRO/devkitA64/aarch64-none-elf/include/_newlib_version.h

refuse() { echo "not fit for a release: $*" >&2; exit 1; }

# The checkout belongs to the runner's user and this runs as root, which git
# does not accept by itself. Said to the git of this script only.
export GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=safe.directory GIT_CONFIG_VALUE_0=$PWD

# uam goes first: the runtime also builds without ours, but with no upscalers.
scripts/build-shader-tools.sh --uam-only
scripts/fetch-borealis.sh
scripts/fetch-lsfg-prep.sh
make app

[ -f "$elf" ] || refuse "$elf is not there"
if grep -aq "built without Ounce2NX's uam" "$elf"; then
    refuse "the runtime was built without Ounce2NX's uam"
fi
# Each library that was linked needs its licence text, and the files their content.
python3 -I scripts/collect-licenses.py --check-runtime-map app/build/game/pkp2nx-game.map
python3 -I tests/release_contents.py build

# The licence texts in third_party/licenses are those of certain versions. The
# log says what this build had, to compare; it is no reason to stop.
echo "built with:"
for package in devkitA64 libnx deko3d switch-tools; do
    dkp-pacman -Q "$package" || echo "$package: no such package"
done
sed -n 's/^#define _NEWLIB_VERSION "\(.*\)"$/newlib \1/p' "$newlib" || true

install -D -m 644 -t "$out/build" build/{pkp2nx-game.nso,PKP2NX.nro,PKP2NX-Rescue.nro,switch-files.json}
install -D -t "$out/external/bin" "$DEVKITPRO"/tools/bin/{npdmtool,nacptool}
