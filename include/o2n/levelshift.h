/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdint.h>

enum {
    O2N_LS_ASIS,
    O2N_LS_SHIFT,
    O2N_LS_DROP,
};

/* a side of a level; 1 at least */
static inline uint32_t o2n_ls_side(uint32_t side, uint32_t level)
{
    const uint32_t small = level < 32u ? side >> level : 0u;
    return small + (small == 0u);
}

/* A copy between two textures of different size, level by level: if the source is
   the destination made *n levels smaller, whether its level belongs n further
   down there (O2N_LS_SHIFT) or has no place (O2N_LS_DROP). */
static inline int o2n_level_shift(uint32_t sw, uint32_t sh, uint32_t slevels, uint32_t dw,
                                  uint32_t dh, uint32_t dlevels, uint32_t level, uint32_t *n)
{
    const uint32_t deepest = 15u;
    if (sw == 0u || sh == 0u || (sw == dw && sh == dh))
        return O2N_LS_ASIS;
    /* the first level that is no longer larger than the source, one way or the other */
    uint32_t down = 0u;
    while (down <= deepest && (o2n_ls_side(dw, down) > sw || o2n_ls_side(dh, down) > sh))
        down++;
    if (down == 0u || down > deepest || o2n_ls_side(dw, down) != sw || o2n_ls_side(dh, down) != sh)
        return O2N_LS_ASIS;
    *n = down;
    if (level >= slevels)
        return O2N_LS_DROP;
    return level + down < dlevels ? O2N_LS_SHIFT : O2N_LS_ASIS;
}
