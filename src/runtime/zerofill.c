/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include "o2n/zerofill.h"

#include <stdatomic.h>

#include "o2n/commit.h"

O2nZeroFill g_o2n_zero_fill = {0};

/* A part that has memory. By the SDK's own memset: the name leads back to here. */
static void clear_part(void *unused, uint64_t start, uint64_t size)
{
    (void)unused;
    o2n_memset_orig((void *)(uintptr_t)start, 0, size);
}

uint64_t o2n_zero_fill(uint64_t start, uint32_t zero, uint64_t size)
{
    (void)zero; /* the hook has looked at it */
    const uint64_t left_alone = o2n_commit_zero_fill(&g_o2n_commit, start, size, clear_part, NULL);
    if (left_alone)
        atomic_fetch_add_explicit(&g_o2n_zero_fill.skipped, left_alone, memory_order_relaxed);
    return start;
}
