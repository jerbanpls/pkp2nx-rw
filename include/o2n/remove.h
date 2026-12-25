/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Removing a game, or parts of it, from the SD card: what belongs to a part, what may be deleted, and doing it. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/config.h"

/* a set of parts is a bit mask */
#define O2N_RM_BIT(part) (1u << (part))
#define O2N_RM_TARGET_MAX 160

/* the parts */
enum {
    O2N_RM_ROMFS = 0,
    O2N_RM_CODE,
    O2N_RM_PACK,
    O2N_RM_FIX,
    O2N_RM_MOVIES,
    O2N_RM_LOGS,
    O2N_RM_SETTINGS,
    O2N_RM_TITLE,
    O2N_RM_PARTS,                    /* how many */
    O2N_RM_GAME = O2N_RM_PARTS
};

/* whose files: the folder on the card with games/ and install/, the game's in games/, and its title's name */
typedef struct {
    const char *root;
    const char *folder;
    const char *title;
} O2nRemoveGame;

typedef struct {
    char path[O2N_PATH_MAX];         /* to delete */
    uint8_t part;                    /* O2N_RM_* */
    bool dir;                        /* with all inside */
} O2nRemoveTarget;

typedef struct {
    O2nRemoveTarget t[O2N_RM_TARGET_MAX];
    uint32_t count;
    bool full;                       /* there was more */
} O2nRemovePlan;

/* called while deleting */
typedef void (*O2nRemoveProgress)(void *ctx, uint32_t removed);

/* ---- names ---- */
const char *o2n_remove_title(unsigned part);
void o2n_title_file_name(const char *name, const char *folder, char *out, size_t size);
/* ---- the guard: nothing outside the game's own places ---- */
bool o2n_remove_folder_ok(const char *folder);
bool o2n_remove_allowed(const O2nRemoveGame *game, const char *path);
/* ---- plan, then run ---- */
int o2n_remove_plan(const O2nRemoveGame *game, uint32_t parts, O2nRemovePlan *plan, char *err,
                    size_t errsz);
int o2n_remove_run(const O2nRemoveGame *game, const O2nRemovePlan *plan,
                   O2nRemoveProgress progress, void *ctx, char *err, size_t errsz);
