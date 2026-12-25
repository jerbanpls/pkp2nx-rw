/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* a side of a level; 1 at least */
static inline uint32_t o2n_ls_side(uint32_t side, uint32_t level)
{
    const uint32_t small = level < 32u ? side >> level : 0u;
    return small + (small == 0u);
}

/* A texture's largest level, and how many levels it has. */
typedef struct {
    uint32_t w, h, levels;
} O2nLevels;

/* How many levels smaller than dst src is as a whole: 0 if it is not dst made
   smaller. */
static inline uint32_t o2n_ls_smaller(O2nLevels src, O2nLevels dst)
{
    uint32_t down = 0u;
    if (src.w == 0u || src.h == 0u)
        return 0u;
    /* the first level that is no longer larger than the source, one way or the other */
    while (down < 16u && (o2n_ls_side(dst.w, down) > src.w || o2n_ls_side(dst.h, down) > src.h))
        down++;
    const bool same = o2n_ls_side(dst.w, down) == src.w && o2n_ls_side(dst.h, down) == src.h;
    return down < 16u && same ? down : 0u;
}

/* A level is copied to the level of the same number in a texture of another
   size: how many levels further down it belongs there (0: it is right as it is),
   or O2N_LS_DROP: it has no place. */
#define O2N_LS_DROP (-1)
static inline int o2n_level_shift(O2nLevels src, O2nLevels dst, uint32_t level)
{
    const uint32_t down = o2n_ls_smaller(src, dst);
    if (down != 0u && level >= src.levels)
        return O2N_LS_DROP;
    return level + down < dst.levels ? (int)down : 0;
}
