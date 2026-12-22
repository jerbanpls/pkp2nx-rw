/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define O2N_ROMFS_AHEAD_CAP   (256u * 1024u)
#define O2N_ROMFS_AHEAD_SMALL (64u * 1024u)

typedef struct {
    uint64_t next;
    uint64_t start;
    uint32_t chunk;
    uint32_t buffered;
    bool sequential;
} O2nRomfsAhead;

typedef struct {
    uint64_t size;
    uint32_t refill;
    uint32_t skip;
    bool hit;
} O2nRomfsReadPlan;

static inline O2nRomfsReadPlan o2n_romfs_ahead_plan(O2nRomfsAhead *a, uint32_t chunk,
                                                    uint64_t off, uint64_t left, uint64_t size) {
    O2nRomfsReadPlan plan = { 0, 0, 0, false };
    plan.size = (size < left) ? size : left;
    bool small = (plan.size != 0u) && (size <= O2N_ROMFS_AHEAD_SMALL);
    bool contiguous = small && a->sequential && (a->chunk == chunk) && (a->next == off);

    if (contiguous && a->buffered != 0u && off >= a->start &&
        (off - a->start) < a->buffered && plan.size <= a->buffered - (off - a->start)) {
        plan.hit = true;
        plan.skip = (uint32_t)(off - a->start);
    } else {
        a->buffered = 0u;
        if (contiguous && left > plan.size) {
            uint64_t r = (left < O2N_ROMFS_AHEAD_CAP) ? left : O2N_ROMFS_AHEAD_CAP;
            plan.refill = (uint32_t)r;
        }
    }

    a->chunk = chunk;
    a->next = off + plan.size;
    a->sequential = small;
    return plan;
}
