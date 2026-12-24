/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#define O2N_VERSION "PKP1.4-pre3"

/* In the game's log folder: "<version> <build ID>", kept by the runtime at every start. The settings app
   compares it with its own version (src/settings/version_check.cpp). */
#define O2N_RUNTIME_VERSION_FILE "runtime-version.txt"
