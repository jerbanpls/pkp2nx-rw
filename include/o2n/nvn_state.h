/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stddef.h>

typedef struct {
    const char *name;
    void *fn;
} O2nNvnEntry;

/* the calls on state objects, sorted by name */
typedef struct {
    const O2nNvnEntry *entry;
    size_t count;
} O2nNvnCalls;
extern const O2nNvnCalls o2n_nvn_state_calls;

void *o2n_nvn_state_lookup(const char *name);
