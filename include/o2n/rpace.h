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

static inline O2nRpace o2n_rpace(uint64_t left, uint32_t probing, uint64_t last_got) {
    O2nRpace p;
    p.light = (left >= O2N_RPACE_LIGHT);
    p.short_laps = false;
    p.ignore_hold = false;
    p.probe_ns = 4000000000ull;
    p.probe_step = 1024u;
    p.every_ns = 2000000000ull;
    p.zram_rounds = 32u;
    p.zram_gap_ns = 25000000ull;

    if (left < O2N_RPACE_SHORT) {
        p.short_laps = true;
        p.probe_ns = 2000000000ull;
        p.probe_step = 2048u;
        p.zram_rounds = 64u;
        p.zram_gap_ns = 5000000ull;
        if (probing != 0u || last_got >= (32ull << 20))
            p.every_ns = 250000000ull;
    }

    if (left < O2N_RPACE_LOW) {
        p.ignore_hold = true;
        p.probe_ns = 1000000000ull;
        p.probe_step = 4096u;
        p.every_ns = 250000000ull;
        p.zram_rounds = 128u;
        p.zram_gap_ns = 2000000ull;
    }
    return p;
}

static inline uint64_t o2n_rpace_rate(const O2nRpace *p, uint32_t batch,
                                      uint64_t chunk, uint32_t warm_pct,
                                      uint64_t round_ns) {
    uint64_t pass_ns = (uint64_t)p->zram_rounds * (p->zram_gap_ns + round_ns);
    uint64_t span = pass_ns > p->every_ns ? pass_ns : p->every_ns;
    uint64_t cold_pct = (uint64_t)(100u - warm_pct);
    uint64_t cold = (uint64_t)(p->zram_rounds / 2u) * (uint64_t)batch * cold_pct / 100ull;
    uint64_t by_loop = cold * chunk * 1000000000ull / span;
    uint64_t by_probe = (uint64_t)p->probe_step * cold_pct / 100ull * chunk * 1000000000ull / span;
    return by_loop < by_probe ? by_loop : by_probe;
}

#endif
