// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Small files of the player's (settings.ini, mods.ini) that are replaced
   whole or not at all: "<path>.new" is written first and then takes the
   place of path. The SD card cannot do that in one step, so a cut between
   the two leaves only the new one, which is whole by then. Read such a file
   with o2n_file_open, which finishes that. */
bool o2n_file_replace(const char *path, const void *data, size_t len);
/* NULL with errno ENOENT: there is no such file. */
FILE *o2n_file_open(const char *path);
/* Removes the file, and before it what a cut left under "<path>.new": alone,
   that would be read as the file. True also when there was none. */
bool o2n_file_remove(const char *path);

#ifdef __cplusplus
}
#endif
