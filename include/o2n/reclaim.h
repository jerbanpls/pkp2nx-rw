/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/commit.h"

bool o2n_reclaim_init(void);
void o2n_reclaim_own(void);
void o2n_reclaim_tick(void);
bool o2n_reclaim_oom_ready(void);
uint64_t o2n_reclaim_now(uint64_t want, bool failed);
uint64_t o2n_reclaim_pauses(void);
uint64_t o2n_reclaim_pause_ns(void);
uint64_t o2n_reclaim_urgent_passes(void);
void o2n_reclaim_set_urgent_below(uint32_t mib);
uint64_t o2n_reclaim_waited_passes(void);
void o2n_reclaim_log_status(bool final);
const O2nReclaimOps *o2n_reclaim_ops(void);
void o2n_pause_lock(void);
void o2n_pause_unlock(void);
