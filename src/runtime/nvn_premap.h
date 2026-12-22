/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/nvn_abi.h"

#define O2N_NVN_PREMAP_CAP    (512u << 10)
#define O2N_NVN_PREMAP_COUNT  8u
#define O2N_NVN_PREMAP_NS     2000000ull
#define O2N_NVN_PREMAP_FRAMES 4u
#define O2N_NVN_PREMAP_FLAGS  (NVN_POOL_CPU_CACHED | NVN_POOL_GPU_CACHED)

typedef struct {
    uint64_t ns;
    uint32_t frame;
    uint32_t attempts;
} O2nNvnPremapBudget;

static inline bool o2n_nvn_premap_candidate(uint32_t flags, uint64_t base,
                                            uint64_t size, uint64_t cap) {
    return flags == O2N_NVN_PREMAP_FLAGS &&
           base != 0ull &&
           size != 0ull &&
           size <= cap &&
           ((base | size) & 0xFFFull) == 0ull;
}

static inline bool o2n_nvn_premap_begin(O2nNvnPremapBudget *budget, uint32_t frame,
                                        uint32_t outstanding, bool pressure) {
    if (budget->frame != frame) {
        budget->frame = frame;
        budget->ns = 0ull;
        budget->attempts = 0u;
    }
    if (pressure || outstanding >= O2N_NVN_PREMAP_COUNT ||
        budget->attempts >= O2N_NVN_PREMAP_COUNT ||
        budget->ns >= O2N_NVN_PREMAP_NS)
        return false;
    budget->attempts++;
    return true;
}
