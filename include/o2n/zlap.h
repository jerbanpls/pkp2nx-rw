/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#ifndef O2N_ZLAP_H
#define O2N_ZLAP_H

#include <stdbool.h>
#include <stdint.h>

/* How often RAM compression goes over the memory, by how short it is. */
typedef enum {
    O2N_ZLAP_CALM,                   /* enough free */
    O2N_ZLAP_SHORT,                  /* getting short */
    O2N_ZLAP_WAITING,                /* someone waits */
} O2nZlapLevel;

typedef struct {
    uint64_t every;                  /* ns until a lap that found little */
    uint64_t force;                  /* ns until a lap in any case */
} O2nZlapTimes;

static inline O2nZlapTimes o2n_zlap_times(O2nZlapLevel level)
{
    const uint64_t s = 1000000000ull;
    if (level == O2N_ZLAP_WAITING)
        return (O2nZlapTimes){0, s};
    if (level == O2N_ZLAP_SHORT)
        return (O2nZlapTimes){5 * s, 10 * s};
    return (O2nZlapTimes){30 * s, 60 * s};
}

/* found: work seen so far; since_ns: time since the last lap */
static inline bool o2n_zlap_due(O2nZlapLevel level, uint32_t found, uint32_t batch,
                                uint64_t since_ns)
{
    O2nZlapTimes t = o2n_zlap_times(level);
    return (found < batch && since_ns >= t.every) || since_ns >= t.force;
}

#endif
