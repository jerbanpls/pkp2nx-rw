#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# The desktop app's typeface, IBM Plex (SIL Open Font License 1.1), goes to
# external/fonts: Sans for the interface, Mono for the activity log.
# build-gui.sh and build-appimage.sh run this. borealis brings the console's
# fonts; the desktop app does not get those.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
. scripts/downloads.sh

commit=ba3013d72a8419a22c758cc51c44e04ac7ea565b
plex() { # <file> <where in IBM's repository, under packages/> <SHA-256>
    pinned_file "https://raw.githubusercontent.com/IBM/plex/$commit/packages/$2" "external/fonts/$1" "$3"
}
plex IBMPlexSans-Regular.ttf plex-sans/fonts/complete/ttf/IBMPlexSans-Regular.ttf \
    b47ebd72b5ce53b60f909033ff84d6fc12358cc147e2981f8c321ad3f36246b6
plex IBMPlexSans-SemiBold.ttf plex-sans/fonts/complete/ttf/IBMPlexSans-SemiBold.ttf \
    c51119b25f4a296da2b66edf3201b9aa1735091ed7efc1fca0313346f3851a4d
plex IBMPlexMono-Regular.ttf plex-mono/fonts/complete/ttf/IBMPlexMono-Regular.ttf \
    7c6fbddca4b700be918f5f6183d9bd4464fa427fe435f0b480d77fe2bb8c5a43
plex OFL.txt plex-sans/fonts/complete/ttf/license.txt \
    91c25c350d3cac39da2736d74f7ba37ef648f5237a4e330a240615bc8d8c4360
echo "  fonts:     IBM Plex ${commit:0:7} (external/fonts)"
