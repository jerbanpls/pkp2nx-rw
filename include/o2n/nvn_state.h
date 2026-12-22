/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stddef.h>

typedef struct {
    const char *name;
    void *fn;
} O2nNvnEntry;

extern const O2nNvnEntry o2n_nvn_state_entries[];
extern const size_t o2n_nvn_state_count;

void *o2n_nvn_state_lookup(const char *name);
