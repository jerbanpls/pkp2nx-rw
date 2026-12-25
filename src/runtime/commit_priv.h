/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* What the parts of lazy memory share: commit_boot.c, commit_test.c,
   commit_status.c, reclaim.c and zram.c. */

#pragma once

#include <switch.h>

#include "o2n/commit.h"

#define LU(x) ((unsigned long)(x))

/* The stack on which the exception entry calls C, and its size; 0: there is none.
   RAM compression makes one of its own. */
extern uint64_t g_o2n_zstack_top;
#define O2N_ENTRY_STACK 0x2000u

/* commit_test.c: true when lazy memory works on this console. A chunk just
   mapped read zero: *fresh_zero. */
bool o2n_commit_self_test(O2nCommit *c, bool *fresh_zero);

/* commit_status.c */
uint64_t o2n_mem_info(uint32_t id);
bool o2n_mem_query(uint64_t addr, MemoryInfo *mi);
/* A walk over the memory map from `at`: the next block, and at moved past it;
   false at the end. */
typedef struct {
    uint64_t at;
    MemoryInfo block;
} O2nMemWalk;
bool o2n_mem_next(O2nMemWalk *walk);
/* Whether a range is free, all in one block: the block at its start, zeros if
   the kernel does not say. */
typedef struct {
    bool free;
    MemoryInfo block;
} O2nMemLook;
O2nMemLook o2n_mem_look(uint64_t addr, uint64_t end);
/* The range kept away from libnx's own mappings. NULL: it cannot be. */
VirtmemReservation *o2n_mem_reserve(uint64_t addr, uint64_t size);

static inline uint32_t o2n_mem_state(const MemoryInfo *mi)
{
    return mi->type & 0xFF;
}
