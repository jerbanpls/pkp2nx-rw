/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#ifndef O2N_GPUMAP_H
#define O2N_GPUMAP_H

#include <stdbool.h>
#include <stdint.h>

static inline bool o2n_gpu_map_now(uint64_t used, uint64_t total, uint64_t need, uint64_t headroom,
                                   uint64_t floor)
{
    if (need == 0 || used > total || need > total - used || need > headroom / 4)
        return false;
    return (total - used - need) >= floor;
}

#endif
