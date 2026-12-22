/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define O2N_SIDE_SIZE (256ULL << 20)

bool o2n_commit_start(uint64_t heap_size, uint32_t chunk_shift, bool aliased);
void o2n_commit_log_status(bool final);
bool o2n_commit_safe_reads(void);
uint32_t o2n_commit_svc_map(uint64_t addr, uint64_t size);
uint32_t o2n_commit_svc_unmap(uint64_t addr, uint64_t size);
