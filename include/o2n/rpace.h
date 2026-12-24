/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#ifndef O2N_RPACE_H
#define O2N_RPACE_H

#include <stdbool.h>
#include <stdint.h>

#define O2N_RPACE_BELOW (512ull << 20)
#define O2N_RPACE_LIGHT (384ull << 20)
#define O2N_RPACE_SHORT (256ull << 20)
#define O2N_RPACE_LOW (128ull << 20)

typedef struct {
    bool light;
    bool short_laps;
    bool ignore_hold;
    uint64_t probe_ns;
    uint32_t probe_step;
    uint64_t every_ns;
    uint32_t zram_rounds;
    uint64_t zram_gap_ns;
} O2nRpace;

/* How the supervisor works, by the memory left: enough, short, low. */
static inline O2nRpace o2n_rpace(uint64_t left, uint32_t probing, uint64_t last_got) {
    const uint64_t ms = 1000000ull;
    if (left < O2N_RPACE_LOW) {
        const O2nRpace low = {
            .short_laps = true, .ignore_hold = true,
            .probe_ns = 1000u * ms, .probe_step = 4096u,
            .every_ns = 250u * ms, .zram_rounds = 128u, .zram_gap_ns = 2u * ms,
        };
        return low;
    }
    if (left < O2N_RPACE_SHORT) {
        /* passes follow each other fast only while they find something */
        const bool worth_it = probing || last_got >> 20 >= 32u;
        const O2nRpace tight = {
            .short_laps = true,
            .probe_ns = 2000u * ms, .probe_step = 2048u,
            .every_ns = (worth_it ? 250u : 2000u) * ms, .zram_rounds = 64u, .zram_gap_ns = 5u * ms,
        };
        return tight;
    }
    const O2nRpace calm = {
        .light = left >= O2N_RPACE_LIGHT,
        .probe_ns = 4000u * ms, .probe_step = 1024u,
        .every_ns = 2000u * ms, .zram_rounds = 32u, .zram_gap_ns = 25u * ms,
    };
    return calm;
}

#endif
