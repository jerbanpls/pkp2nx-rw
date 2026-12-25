#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# ninja with as many compilers at once as this computer has threads and free memory for.
# O2N_JOBS=<number> decides otherwise. usage: scripts/ninja.sh <ninja's arguments...>
exec ninja -j "${O2N_JOBS:-$(python3 -I "$(dirname "${BASH_SOURCE[0]}")/../tools/host/o2n_guard.py")}" "$@"
