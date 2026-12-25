/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The memory pool that graphics blocks come from, apart from the runtime's
   normal heap. All calls belong to the graphics side (src/runtime/arena.c). */
#pragma once

#include <stdbool.h>
#include <stddef.h>

/* One block, align a power of two; NULL when neither the pool nor its spill has room. */
void *o2n_gpu_arena_alloc(size_t align, size_t size);
/* Whether a pointer came from here. */
bool o2n_gpu_arena_owns(const void *block);
/* Takes a block back. False: it did not come from here, and nothing was done. */
bool o2n_gpu_arena_free(void *block);

/* Housekeeping: hand unused spill memory back; install the spill's allocator hooks. */
void o2n_gpu_arena_trim(void);
void o2n_gpu_arena_spill_hooks(void);
