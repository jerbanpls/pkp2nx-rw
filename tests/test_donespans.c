/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* include/o2n/donespans.h as the texture conversion uses it (src/runtime/nvn/tiled.c): the parts of
   a texture come in any order and more than once, and each byte is to be converted exactly once.
   Build: cc -std=gnu11 -Wall -Iinclude tests/test_donespans.c src/common/donespans.c */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "o2n/donespans.h"

static unsigned char g_times[64]; /* how often each byte was converted */

static bool flush(O2nDoneSpans *s, uint64_t lo, uint64_t hi)
{
    const O2nDoneSpan all = {lo, hi};
    O2nDoneSpan gap;
    for (O2nDoneSpan left = all; o2n_done_gap(s, left, &gap); left.lo = gap.hi) {
        for (uint64_t i = gap.lo; i < gap.hi; i++) {
            g_times[i]++;
        }
    }
    return o2n_done_add(s, all);
}

static void once_in(uint64_t lo, uint64_t hi)
{
    for (uint64_t i = 0; i < sizeof(g_times); i++) {
        assert(g_times[i] == (i >= lo && i < hi));
    }
}

int main(void)
{
    /* Two parts with a gap, the smaller one again, then all of it. */
    O2nDoneSpans s = {0};
    assert(!o2n_done_all(&s, (O2nDoneSpan){0, 8}));
    assert(flush(&s, 40, 60) && flush(&s, 0, 8) && s.n == 2);
    assert(flush(&s, 0, 8) && flush(&s, 4, 44) && s.n == 1);
    assert(!o2n_done_all(&s, (O2nDoneSpan){0, 64}));
    assert(flush(&s, 0, 64) && o2n_done_all(&s, (O2nDoneSpan){0, 64}));
    once_in(0, 64);

    /* Parts that touch are one; from the back to the front as well. */
    memset(g_times, 0, sizeof(g_times));
    s = (O2nDoneSpans){0};
    for (uint64_t at = 64; at; at -= 8) {
        assert(flush(&s, at - 8, at) && s.n == 1);
    }
    once_in(0, 64);

    /* Every order of four parts with gaps, then the whole. */
    for (unsigned order = 0; order < 256; order++) {
        memset(g_times, 0, sizeof(g_times));
        s = (O2nDoneSpans){0};
        for (unsigned i = 0; i < 4; i++) {
            const uint64_t at = (order >> 2 * i & 3) * 16u;
            assert(flush(&s, at, at + 8));
        }
        assert(flush(&s, 0, 64) && s.n == 1);
        once_in(0, 64);
    }

    /* A fifth part: the smallest is forgotten, and that is said. */
    s = (O2nDoneSpans){0};
    assert(flush(&s, 0, 4) && flush(&s, 10, 12) && flush(&s, 20, 24) && flush(&s, 30, 34));
    assert(!flush(&s, 40, 44) && s.n == 4);
    assert(!o2n_done_all(&s, (O2nDoneSpan){10, 12}) && o2n_done_all(&s, (O2nDoneSpan){40, 44}));
    printf("test_donespans: PASS\n");
    return 0;
}
