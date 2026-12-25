/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Finding the player's own game files on the card. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/config.h"

/* Program modules a game can have: rtld, main, sdk and subsdk0 to 9. */
#define O2N_MAX_MODULES 13

/* What one game folder holds. The program and its data may come from
   different versions of the game (an update over the base game). */
typedef struct {
    char name[O2N_NAME_MAX]; /* the game's folder, without the path */
    char dir[O2N_PATH_MAX], exefs[O2N_PATH_MAX], romfs[O2N_PATH_MAX];
    uint32_t exefs_version, romfs_version;
    bool has_npdm; /* main.npdm is beside the program */

    /* The modules present, in the order they are loaded. */
    uint32_t module_count;
    char modules[O2N_MAX_MODULES][12];
} O2nDump;

/* Names of the folders in games_dir that could be games, at most cap; how many. */
int o2n_dump_list(const char *games_dir, char names[][O2N_NAME_MAX], int cap);
/* Fills in *dump for one folder: 0, or not 0 with the reason in err. */
int o2n_dump_discover(const char *game_dir, O2nDump *dump, char *err, size_t errsz);
/* Whether the data is an update's and the program is not of the same update: two
   versions that do not fit. An update without data of its own goes with the
   base game's, which is no such mix. */
bool o2n_dump_mixed(const O2nDump *dump);
