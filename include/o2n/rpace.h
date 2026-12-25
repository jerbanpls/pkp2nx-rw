/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#ifndef O2N_RPACE_H
#define O2N_RPACE_H

#include <stdbool.h>
#include <stdint.h>

/* Bytes of free memory. There is work only below O2N_RPACE_BELOW, */
#define O2N_RPACE_BELOW (512ull << 20)
#define O2N_RPACE_LIGHT (384ull << 20) /* gentle from here up */
#define O2N_RPACE_SHORT (256ull << 20) /* memory is short below this, */
#define O2N_RPACE_LOW   (128ull << 20) /* and low below this */

/* Work done in rounds, with a sleep after each. */
typedef struct {
    uint32_t most;
    uint64_t gap_ns;
} O2nRpaceRounds;

typedef struct {
    bool light;
    bool short_laps;
    bool ignore_hold;
    uint64_t probe_ns;
    uint32_t probe_step;
    uint64_t every_ns;
    O2nRpaceRounds squeeze; /* of RAM compression, a background pass */
} O2nRpace;

/* How the supervisor works, by the memory left: enough, short, low. */
static inline O2nRpace o2n_rpace(uint64_t left, uint32_t probing, uint64_t last_got) {
    const uint64_t ms = 1000000u; /* in ns */
    if (left < O2N_RPACE_LOW) {
        const O2nRpace low = {
            .short_laps = true, .ignore_hold = true,
            .probe_ns = 1000u * ms, .probe_step = 4096u,
            .every_ns = 250u * ms, .squeeze = {128u, 2u * ms},
        };
        return low;
    }
    if (left < O2N_RPACE_SHORT) {
        /* passes follow each other fast only while they find something */
        const bool worth_it = probing || last_got >> 20 >= 32u;
        const O2nRpace tight = {
            .short_laps = true,
            .probe_ns = 2000u * ms, .probe_step = 2048u,
            .every_ns = (worth_it ? 250u : 2000u) * ms, .squeeze = {64u, 5u * ms},
        };
        return tight;
    }
    const O2nRpace calm = {
        .light = left >= O2N_RPACE_LIGHT,
        .probe_ns = 4000u * ms, .probe_step = 1024u,
        .every_ns = 2000u * ms, .squeeze = {32u, 25u * ms},
    };
    return calm;
}

#endif
