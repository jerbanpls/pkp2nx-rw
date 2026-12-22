/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* Where the modules of a game go in one block of memory, one after another, with room for rewrite stubs behind them. */
#pragma once

#include <stdint.h>

#include "o2n/dump.h"
#include "o2n/nso.h"

typedef struct {
    char name[12];                   /* main, sdk, ... */
    O2nNsoHeader hdr;                /* its segments */
    uint64_t offset;                 /* in the block */
    uint64_t size;                   /* in memory */
} O2nModuleLayout;

typedef struct {
    O2nModuleLayout mod[O2N_MAX_MODULES]; /* in load order */
    uint32_t count;
    uint64_t patch_offset;           /* stubs */
    uint64_t patch_size;
    uint64_t total_size;             /* of the block */
} O2nArenaLayout;

/* add each module, then finish */
void o2n_layout_add(O2nArenaLayout *l, const char *name, const O2nNsoHeader *hdr);
void o2n_layout_finish(O2nArenaLayout *l, uint64_t patch_words);
