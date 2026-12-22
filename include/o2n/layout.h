/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdint.h>

#include "o2n/dump.h"
#include "o2n/nso.h"

typedef struct {
    char name[12];
    O2nNsoHeader hdr;
    uint64_t offset;
    uint64_t size;
} O2nModuleLayout;

typedef struct {
    O2nModuleLayout mod[O2N_MAX_MODULES];
    uint32_t count;
    uint64_t patch_offset;
    uint64_t patch_size;
    uint64_t total_size;
} O2nArenaLayout;

void o2n_layout_add(O2nArenaLayout *l, const char *name, const O2nNsoHeader *hdr);
void o2n_layout_finish(O2nArenaLayout *l, uint64_t patch_words);
