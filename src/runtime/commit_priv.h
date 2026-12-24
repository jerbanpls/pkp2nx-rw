/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* What the parts of lazy memory share: commit_boot.c, commit_test.c,
   commit_status.c, reclaim.c and zram.c. */

#pragma once

#include <switch.h>

#include "o2n/commit.h"

#define LU(x) ((unsigned long)(x))

/* commit_test.c: true when lazy memory works on this console. A chunk just
   mapped read zero: *fresh_zero. */
bool o2n_commit_self_test(O2nCommit *c, bool *fresh_zero);

/* commit_status.c */
uint64_t o2n_mem_info(uint32_t id);
bool o2n_mem_query(uint64_t addr, MemoryInfo *mi);
/* The block at *at, and *at moved past it; false at the end. */
bool o2n_mem_next(uint64_t *at, MemoryInfo *mi);

/* Whether [addr, end) is free, all in one block: *mi, zeros if the kernel does
   not say. */
static inline bool o2n_mem_free_to(uint64_t addr, uint64_t end, MemoryInfo *mi)
{
    return o2n_mem_query(addr, mi) && mi->type == MemType_Unmapped && mi->addr + mi->size >= end;
}

static inline uint32_t o2n_mem_state(const MemoryInfo *mi)
{
    return mi->type & 0xFF;
}
