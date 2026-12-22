#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# The desktop app opens the system's own file and folder windows with
# portable-file-dialogs (WTFPL). It is one header; this puts it and its licence
# into external/portable-file-dialogs. build-gui.sh and build-appimage.sh run it.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
. scripts/downloads.sh

commit=c12ea8c9a727f5320a2b4570aee863bbede2a204
from=https://raw.githubusercontent.com/samhocevar/portable-file-dialogs/$commit
to=external/portable-file-dialogs
pinned_file "$from/portable-file-dialogs.h" "$to/portable-file-dialogs.h" \
    5cb1e6e63af588a274c676519be4cd763ce77904632c58a5b1393b438d1c7c6a
pinned_file "$from/COPYING" "$to/COPYING" \
    d20ad7990610153b563c52681da860b8302afcf0778f75237f8815c07d05141f
echo "  pfd:       ${commit:0:7} ($to)"
