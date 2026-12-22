/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/config.h"

#define O2N_RM_BIT(part) (1u << (part))
#define O2N_RM_TARGET_MAX 160

enum {
    O2N_RM_ROMFS = 0,
    O2N_RM_CODE,
    O2N_RM_PACK,
    O2N_RM_FIX,
    O2N_RM_MOVIES,
    O2N_RM_LOGS,
    O2N_RM_SETTINGS,
    O2N_RM_TITLE,
    O2N_RM_PARTS,
    O2N_RM_GAME = O2N_RM_PARTS
};

typedef struct {
    char path[O2N_PATH_MAX];
    uint8_t part;
    bool dir;
} O2nRemoveTarget;

typedef struct {
    O2nRemoveTarget t[O2N_RM_TARGET_MAX];
    uint32_t count;
} O2nRemovePlan;

typedef void (*O2nRemoveProgress)(void *ctx, uint32_t removed);

const char *o2n_remove_title(unsigned part);
void o2n_title_file_name(const char *name, const char *folder, char *out, size_t size);
bool o2n_remove_folder_ok(const char *folder);
bool o2n_remove_allowed(const char *root, const char *folder, const char *title, const char *path);
int o2n_remove_plan(const char *root, const char *folder, const char *title,
                    uint32_t parts, O2nRemovePlan *plan, char *err, size_t errsz);
int o2n_remove_run(const char *root, const char *folder, const char *title,
                   const O2nRemovePlan *plan, O2nRemoveProgress progress, void *ctx,
                   char *err, size_t errsz);
