/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* gpu_pool_premap: which pools get their GPU block ahead of the first use, and
 * how much of a frame goes into that. nvn_dk.c has the blocks. */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/nvn_abi.h"

#define O2N_PREMAP_POOL_MAX 0x80000u /* bytes; mapping a larger one takes too long */
#define O2N_PREMAP_BLOCKS   8u       /* that wait for their use, and tries in a frame */
#define O2N_PREMAP_FRAME_NS 2000000u /* the most a frame may spend */
#define O2N_PREMAP_WAIT     4u       /* frames a block waits for its use */

/* What a frame has spent. */
typedef struct {
    uint32_t frame, tries;
    uint64_t ns;
} O2nPremapSpent;

/* A small pool of whole pages that both the CPU and the GPU cache: what games
 * make many of while they load. */
static inline bool o2n_premap_fits(uint32_t flags, uint64_t cpu, uint64_t size)
{
    const bool pages = cpu && !((cpu | size) % 0x1000u);
    return pages && size - 1 < O2N_PREMAP_POOL_MAX &&
           flags == (NVN_POOL_CPU_CACHED | NVN_POOL_GPU_CACHED);
}

/* Whether frame has anything left to spend. */
static inline bool o2n_premap_left(O2nPremapSpent *s, uint32_t frame)
{
    if (s->frame != frame) {
        *s = (O2nPremapSpent){.frame = frame};
    }
    return s->tries < O2N_PREMAP_BLOCKS && s->ns < O2N_PREMAP_FRAME_NS;
}
