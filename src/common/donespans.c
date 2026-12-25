/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include "o2n/donespans.h"

bool o2n_done_gap(const O2nDoneSpans *s, O2nDoneSpan in, O2nDoneSpan *gap)
{
    for (uint32_t i = 0; i < s->n && in.lo < in.hi; i++) {
        const O2nDoneSpan done = s->at[i];
        if (done.hi <= in.lo) {
            continue;
        }
        if (done.lo > in.lo) {
            in.hi = done.lo < in.hi ? done.lo : in.hi;
            break;
        }
        in.lo = done.hi;
    }
    *gap = in;
    return in.lo < in.hi;
}

bool o2n_done_all(const O2nDoneSpans *s, O2nDoneSpan in)
{
    O2nDoneSpan gap;
    return !o2n_done_gap(s, in, &gap);
}

bool o2n_done_add(O2nDoneSpans *s, O2nDoneSpan more)
{
    O2nDoneSpan all[O2N_DONE_SPANS + 1];
    uint32_t n = 0, i = 0;
    for (; i < s->n && s->at[i].hi < more.lo; i++) {
        all[n++] = s->at[i];
    }
    for (; i < s->n && s->at[i].lo <= more.hi; i++) { /* they overlap or touch */
        more.lo = s->at[i].lo < more.lo ? s->at[i].lo : more.lo;
        more.hi = s->at[i].hi > more.hi ? s->at[i].hi : more.hi;
    }
    all[n++] = more;
    for (; i < s->n; i++) {
        all[n++] = s->at[i];
    }

    const bool full = n > O2N_DONE_SPANS;
    uint32_t least = full ? 0 : n;
    for (i = 1; full && i < n; i++) {
        least = all[i].hi - all[i].lo < all[least].hi - all[least].lo ? i : least;
    }
    s->n = 0;
    for (i = 0; i < n; i++) {
        if (i != least) {
            s->at[s->n++] = all[i];
        }
    }
    return !full;
}
