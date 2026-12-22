/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include "o2n/zerofill.h"

#include <stdatomic.h>

#include "o2n/commit.h"

extern O2nCommit g_o2n_commit;
extern void *o2n_memset_orig(void *dst, int c, size_t n);

O2nZeroFill g_o2n_zero_fill = {0};

static void fill_zero_cb(void *ctx, uint64_t addr, uint64_t size)
{
    (void)ctx;
    o2n_memset_orig((void *)(uintptr_t)addr, 0, (size_t)size);
}

void *o2n_zero_fill(void *dst, int c, size_t n)
{
    (void)c;
    uint64_t skipped =
        o2n_commit_zero_fill(&g_o2n_commit, (uint64_t)(uintptr_t)dst, (uint64_t)n, fill_zero_cb,
                             NULL);
    if (skipped != 0)
        atomic_fetch_add_explicit(&g_o2n_zero_fill.skipped, skipped, memory_order_relaxed);
    return dst;
}
