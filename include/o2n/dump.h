/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/config.h"

#define O2N_MAX_MODULES 13

typedef struct {
    char name[O2N_NAME_MAX];
    char dir[O2N_PATH_MAX];
    char exefs[O2N_PATH_MAX];
    char romfs[O2N_PATH_MAX];
    uint32_t exefs_version;
    uint32_t romfs_version;
    bool has_npdm;
    uint32_t module_count;
    char modules[O2N_MAX_MODULES][12];
} O2nDump;

int o2n_dump_discover(const char *game_dir, O2nDump *dump, char *err, size_t errsz);
int o2n_dump_list(const char *games_dir, char names[][O2N_NAME_MAX], int cap);
