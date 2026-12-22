/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#ifndef O2N_GPUMAP_H
#define O2N_GPUMAP_H

/* Whether the graphics driver may map a pool at once (game.ini gpu_map_quick). */

#include <stdbool.h>
#include <stdint.h>

/* Yes if need bytes still fit in the total, are at most a quarter of the
   headroom, and leave at least floor bytes free. */
static inline bool o2n_gpu_map_now(uint64_t used, uint64_t total, uint64_t need, uint64_t headroom,
                                   uint64_t floor)
{
    if (need == 0 || need > headroom / 4 || used > total)
        return false;

    const uint64_t unused = total - used;
    return need <= unused && unused - need >= floor;
}

#endif
