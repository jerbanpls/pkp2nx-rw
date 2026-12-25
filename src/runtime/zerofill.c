/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include "o2n/zerofill.h"

#include <stdatomic.h>

#include "o2n/commit.h"

O2nZeroFill g_o2n_zero_fill = {0};

/* The hook puts a branch in the place of one instruction and the entry repeats
   it, so it has to be that one: cbz of x2, the size; where it goes to does not
   matter. */
bool o2n_zero_fill_can_hook(uint32_t first)
{
    return first >> 24 == 0xB4u && (first & 0x1Fu) == 2u;
}

void o2n_zero_fill_hooked(uint64_t body)
{
    g_o2n_zero_fill.body = body;
    g_o2n_zero_fill.large = body;
}

void o2n_zero_fill_start(void)
{
    __atomic_store_n(&g_o2n_zero_fill.large, (uint64_t)(uintptr_t)o2n_zero_fill, __ATOMIC_RELEASE);
}

/* A part that has memory. By the SDK's own memset: the name leads back to here. */
static void clear_part(uint64_t start, uint64_t size)
{
    o2n_memset_orig((void *)(uintptr_t)start, 0, size);
}

uint64_t o2n_zero_fill(uint64_t start, uint32_t zero, uint64_t size)
{
    (void)zero; /* the hook has looked at it */
    const uint64_t left_alone = o2n_commit_zero_fill(&g_o2n_commit, start, size, clear_part);
    if (left_alone)
        atomic_fetch_add_explicit(&g_o2n_zero_fill.skipped, left_alone, memory_order_relaxed);
    return start;
}
