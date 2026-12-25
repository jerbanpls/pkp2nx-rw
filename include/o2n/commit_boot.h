/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Switching the game's heap to memory that is mapped on first touch
   (o2n/commit.h), and the calls that belong to the running console. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Room kept beside the heap for mappings of the runtime's own. */
#define O2N_SIDE_SIZE (256ull << 20)

/* Reserves the range and turns it on; aliased: see o2n/heapalias.h. */
bool o2n_commit_start(uint64_t heap_size, uint32_t chunk_shift, bool aliased);
/* Whether o2n_safe_all_zero and o2n_safe_copy may be used (their faults are caught). */
bool o2n_commit_safe_reads(void);
/* The status line; final: the last one of the run. */
void o2n_commit_log_status(bool final);

/* The two kernel calls, as O2nCommitMapFn. */
uint32_t o2n_commit_svc_map(uint64_t addr, uint64_t size);
uint32_t o2n_commit_svc_unmap(uint64_t addr, uint64_t size);
