/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdint.h>

enum {
    O2N_LS_ASIS,
    O2N_LS_SHIFT,
    O2N_LS_DROP,
};

static inline uint32_t o2n_ls_side(uint32_t side, uint32_t level)
{
    uint32_t v = side >> (level < 31u ? level : 31u);
    return v ? v : 1u;
}

static inline int o2n_level_shift(uint32_t sw, uint32_t sh, uint32_t slevels, uint32_t dw,
                                  uint32_t dh, uint32_t dlevels, uint32_t level, uint32_t *n)
{
    if (!sw || !sh || sw > dw || sh > dh || (sw == dw && sh == dh))
        return O2N_LS_ASIS;
    for (uint32_t k = 1u; k <= 15u; ++k) {
        if (o2n_ls_side(dw, k) == sw && o2n_ls_side(dh, k) == sh) {
            *n = k;
            if (level >= slevels)
                return O2N_LS_DROP;
            if (level + k < dlevels)
                return O2N_LS_SHIFT;
            return O2N_LS_ASIS;
        }
    }
    return O2N_LS_ASIS;
}
