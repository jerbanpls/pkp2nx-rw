/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Which parts of a stretch are done, so that nothing is done twice: up to
   O2N_DONE_SPANS spans [lo, hi), in order and with gaps between them. All zero:
   nothing is done yet. The caller locks. */
#define O2N_DONE_SPANS 4u
typedef struct {
    uint64_t lo, hi;
} O2nDoneSpan;
typedef struct {
    uint32_t n;
    O2nDoneSpan at[O2N_DONE_SPANS];
} O2nDoneSpans;

/* The first part of `in` that is not done; false: there is none. */
bool o2n_done_gap(const O2nDoneSpans *s, O2nDoneSpan in, O2nDoneSpan *gap);
/* Marks a span that is not empty as done. False: there was no room for all
   parts, and the smallest was forgotten. */
bool o2n_done_add(O2nDoneSpans *s, O2nDoneSpan more);
/* Whether all of `in` is done. */
bool o2n_done_all(const O2nDoneSpans *s, O2nDoneSpan in);
