/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Dynamic resolution while the game runs: the render size goes down when frames take too long and back up when there is room. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/pgate.h"

/* the controller, for one thread */
typedef struct {
    uint32_t rw, rh;                 /* largest size */
    uint32_t sw, sh;                 /* step */
    uint32_t steps;                  /* steps to the floor */
    uint32_t at;                     /* current step */
    O2nSgtCount count;
    uint64_t last_of;                /* frame last noted */
    uint64_t hold_to;                /* ignore until then */
    uint64_t downs, ups;             /* changes */
} O2nLiveSize;

typedef struct {
    uint32_t w, h;
} O2nLiveDim;

/* 0 steps, and so off, if there is nothing between the two sizes */
void o2n_live_init(O2nLiveSize *l, O2nLiveDim largest, O2nLiveDim floor, O2nLiveDim step);
/* the size to render with now: width in the low half, height in the high one */
uint64_t o2n_live_size(const O2nLiveSize *l);
/* note a frame's GPU time; true when the size changed */
bool o2n_live_note(O2nLiveSize *l, uint64_t ns, uint64_t budget_ns,
                   uint64_t of, uint64_t hold);
