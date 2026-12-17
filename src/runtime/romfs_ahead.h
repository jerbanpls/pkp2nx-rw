/* Read-ahead window for RomFS reads (romfs_read_ahead = on).
 *
 * The window rules are from P4rfa1t/Ounce2NX commit 5fa484d ("Read ahead on
 * sequential packed RomFS requests", MIT, Copyright (c) 2026 Ounce2NX
 * contributors). There they cover one packed image; here the window follows
 * one file of the game's RomFS at a time (romfs_io.c ahead_read), because a
 * game such as Pokopia reads its data from a few dozen large loose files. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define O2N_ROMFS_AHEAD_CAP (256u * 1024u)
#define O2N_ROMFS_AHEAD_SMALL (64u * 1024u)

typedef struct {
    uint64_t next, start;
    uint32_t chunk, buffered;
    bool sequential;
} O2nRomfsAhead;

typedef struct {
    uint64_t size;
    uint32_t refill, skip;
    bool hit;
} O2nRomfsReadPlan;

/* Offsets are within one chunk (here: one file). A small contiguous request
   trains or consumes the window; seeks, large reads and chunk changes
   discard it. */
static inline O2nRomfsReadPlan o2n_romfs_ahead_plan(O2nRomfsAhead *a, uint32_t chunk,
                                                    uint64_t off, uint64_t left, uint64_t size)
{
    O2nRomfsReadPlan plan = {.size = size < left ? size : left};
    bool small = plan.size && size <= O2N_ROMFS_AHEAD_SMALL;
    bool contiguous = small && a->sequential && a->chunk == chunk && a->next == off;
    if (contiguous && a->buffered && off >= a->start && off - a->start < a->buffered &&
        plan.size <= a->buffered - (off - a->start)) {
        plan.hit = true;
        plan.skip = (uint32_t)(off - a->start);
    } else {
        a->buffered = 0;
        if (contiguous && left > plan.size) {
            plan.refill = left < O2N_ROMFS_AHEAD_CAP ? (uint32_t)left : O2N_ROMFS_AHEAD_CAP;
        }
    }
    a->chunk = chunk;
    a->next = off + plan.size;
    a->sequential = small;
    return plan;
}
