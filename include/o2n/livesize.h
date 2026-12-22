/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/pgate.h"

#define O2N_LIVE_OVER 95u
#define O2N_LIVE_UNDER 80u
#define O2N_LIVE_AIM 85u
#define O2N_LIVE_OVER_N 3u
#define O2N_LIVE_UNDER_N 15u

typedef struct {
    uint32_t rw, rh;
    uint32_t sw, sh;
    uint32_t steps;
    uint32_t at;
    O2nSgtCount count;
    uint64_t last_of;
    uint64_t hold_to;
    uint64_t downs, ups;
} O2nLiveSize;

void o2n_live_init(O2nLiveSize *l, uint32_t rw, uint32_t rh,
                   uint32_t fw, uint32_t fh, uint32_t sw, uint32_t sh);
uint64_t o2n_live_size(const O2nLiveSize *l);
bool o2n_live_note(O2nLiveSize *l, uint64_t ns, uint64_t budget_ns,
                   uint64_t of, uint64_t hold);
