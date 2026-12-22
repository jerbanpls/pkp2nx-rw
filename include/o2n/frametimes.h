/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdint.h>
#include <stdio.h>

#define O2N_FT_BIN_NS 250000ull
#define O2N_FT_BINS 1000u

typedef struct {
    uint32_t bin[O2N_FT_BINS + 1];
    uint64_t n;
} O2nFrameHist;

static inline void o2n_ft_add(O2nFrameHist *h, uint64_t ns) {
    uint64_t i = ns / O2N_FT_BIN_NS;
    if (i >= O2N_FT_BINS) i = O2N_FT_BINS;
    h->bin[i]++;
    h->n++;
}

static inline uint32_t o2n_ft_low_us(const O2nFrameHist *h, uint32_t permille) {
    if (h->n == 0 || permille == 0 || permille > 1000u) return 0u;
    uint64_t rank = (h->n * (1000u - permille) + 999u) / 1000u;
    if (rank == 0) rank = 1u;
    uint64_t seen = 0;
    uint32_t step_us = (uint32_t)(O2N_FT_BIN_NS / 1000u);
    for (uint32_t i = 0; i <= O2N_FT_BINS; i++) {
        seen += h->bin[i];
        if (seen >= rank)
            return (i == O2N_FT_BINS) ? (O2N_FT_BINS * step_us) : ((i + 1u) * step_us);
    }
    return 0u;
}

static inline uint32_t o2n_ft_low_fps10(const O2nFrameHist *h, uint32_t permille) {
    uint32_t us = o2n_ft_low_us(h, permille);
    return us ? (10000000u / us) : 0u;
}

static inline int o2n_ft_text(const O2nFrameHist *h, char *out, size_t outsz) {
    uint32_t a = o2n_ft_low_fps10(h, 10u);
    uint32_t b = o2n_ft_low_fps10(h, 1u);
    if (!a || !b) return snprintf(out, outsz, "1%% low n/a, 0.1%% low n/a");
    return snprintf(out, outsz, "1%% low %u.%u fps, 0.1%% low %u.%u fps",
                    a / 10u, a % 10u, b / 10u, b % 10u);
}
