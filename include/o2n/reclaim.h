/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Takes back memory of the lazy heap that the game no longer needs: chunks of zeros, and with RAM compression idle ones. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/commit.h"

/* ---- running ---- */
bool o2n_reclaim_init(void); /* once, when lazy memory is up; false: it stays off */
void o2n_reclaim_own(void);  /* also take what the game maps itself */
void o2n_reclaim_tick(void); /* the supervisor, each round */
/* when memory is short */
bool o2n_reclaim_oom_ready(void); /* enough time since the last pass for a failed map */
/* A pass on the calling thread for want bytes; failed: a map had no memory. Does nothing
   soon after the last one. */
void o2n_reclaim_now(uint64_t want, bool failed);
/* ---- counts ---- */
typedef enum {
    O2N_RECLAIM_PAUSES,              /* of the game, */
    O2N_RECLAIM_PAUSE_NS,            /* and how long they were in all */
    O2N_RECLAIM_URGENT,              /* passes that could not wait, */
    O2N_RECLAIM_WAITED,              /* and those of them for a failed map */
    O2N_RECLAIM_STEPS,               /* of any pass: it goes on while this grows */
    O2N_RECLAIM_COUNTS
} O2nReclaimCount;
uint64_t o2n_reclaim_count(O2nReclaimCount which); /* since the start; any thread */
void o2n_reclaim_log_status(bool final);
/* with less than this free, a pass that nobody waits for is an urgent one too */
void o2n_reclaim_set_urgent_below(uint32_t mib);
/* the system calls used, shared with RAM compression */
extern const O2nReclaimOps g_o2n_reclaim_ops;
/* holds off the game's other threads */
void o2n_pause_lock(void);
void o2n_pause_unlock(void);
