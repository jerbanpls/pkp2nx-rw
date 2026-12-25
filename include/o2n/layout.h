/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* Where the modules of a game go in one block of memory, one after another, with room for rewrite stubs behind them. */
#pragma once

#include <stdbool.h>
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
    uint32_t count;                  /* modules added */
    uint64_t patch_offset;           /* stubs */
    uint64_t patch_size;             /* whole pages */
    uint64_t total_size;             /* of the block */
} O2nArenaLayout;

/* Starts as all zero. Add each module (false: there is no room for one more), then finish
   once: only then are the patch area and the block's size known. Before that, total_size
   is what the modules take. */
bool o2n_layout_add(O2nArenaLayout *lay, const char *name, const O2nNsoHeader *hdr);
void o2n_layout_finish(O2nArenaLayout *lay, uint64_t patch_words);
