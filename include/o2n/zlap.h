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

/* Whether the next lap starts now. found: work seen in the last one, and with
   less than a batch the next comes sooner; since_ns: time since then. */
static inline bool o2n_zlap_due(O2nZlapLevel level, uint32_t found, uint32_t batch,
                                uint64_t since_ns)
{
    const bool little = found < batch;
    uint32_t seconds;
    switch (level) {
    case O2N_ZLAP_WAITING: seconds = little ? 0u : 1u; break;
    case O2N_ZLAP_SHORT:   seconds = little ? 5u : 10u; break;
    default:               seconds = little ? 30u : 60u; break;
    }
    return since_ns >= seconds * 1000000000ull;
}

#endif
