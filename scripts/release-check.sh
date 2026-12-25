#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# Is this tree ready for a release with this tag? The version in the code has to
# be the tag's: the apps offer the same update forever if it is not. And
# CHANGELOG.md needs a list for it.
# usage: scripts/release-check.sh <tag>, such as vPKP1.4
set -euo pipefail
tag="${1:?usage: scripts/release-check.sh <tag>}"
cd "$(dirname "${BASH_SOURCE[0]}")/.."
version=$(sed -nE 's/^#define O2N_VERSION "([^"]*)".*/\1/p' include/o2n/version.h)
if [ "v$version" != "$tag" ]; then
    echo "release-check: the tag is $tag, but include/o2n/version.h says \"$version\"" >&2
    exit 1
fi
./scripts/release-notes.sh "$tag" >/dev/null
echo "release-check: $tag fits the code and has its list of changes"
