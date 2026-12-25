// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/spanset.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>

static atomic_int failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed %s\n", __LINE__, #expr); \
    ++failures; \
} } while (0)

static O2nSpanSet index_set;
static atomic_bool ready, stop;

static void expect(uint64_t address, int result, uint32_t tag)
{
    O2nSpanAnswer got = o2n_spanset_find(&index_set, address);
    CHECK(got.found == result);
    if (result == 1) {
        CHECK(got.span.tag == tag);
        CHECK(got.span.lo <= address && address < got.span.hi);
    }
    CHECK(!(index_set.seq & 1));
}

static void *reader(void *unused)
{
    (void)unused;
    ready = true;
    do {
        O2nSpanAnswer a = o2n_spanset_find(&index_set, 51);
        CHECK(a.found == -1 ||
              (a.found == 1 && a.span.lo == 50 && a.span.hi == 60 &&
               a.span.tag == 3 && a.span.aux == 987));
        a = o2n_spanset_find(&index_set, 12);
        CHECK(a.found <= 0 || a.span.tag == 7);
    } while (!stop);
    return NULL;
}

int main(void)
{
    O2nSpanSet *s = &index_set;
    expect(0, 0, 0);
    CHECK(o2n_spanset_add(s, (O2nSpan){50, 60, 3, 987}));
    CHECK(o2n_spanset_add(s, (O2nSpan){10, 20, 7, 0}));
    CHECK(o2n_spanset_add(s, (O2nSpan){20, 30, 7, 1}));
    CHECK(o2n_spanset_add(s, (O2nSpan){70, UINT64_MAX, 7, 2}));
    CHECK(o2n_spanset_add(s, (O2nSpan){16, 16, 5, 0}));
    CHECK(s->n == 4 && !s->lost);
    for (unsigned i = 1; i < s->n; ++i)
        CHECK(s->e[i-1].hi <= s->e[i].lo);
    expect(9, 0, 0);
    expect(10, 1, 7);
    expect(19, 1, 7);
    expect(20, 1, 7);
    expect(30, 0, 0);
    expect(55, 1, 3);
    expect(60, 0, 0);
    expect(UINT64_MAX-1, 1, 7);
    expect(UINT64_MAX, 0, 0);
    O2nSpanAnswer last = o2n_spanset_find(s, 59);
    O2nSpan hit = last.span;
    CHECK(last.found == 1);
    CHECK(hit.lo == 50 && hit.hi == 60 && hit.tag == 3 && hit.aux == 987);
    CHECK(o2n_spanset_drop(s, 7) == 3);
    CHECK(o2n_spanset_drop(s, 7) == 0 && s->n == 1);
    expect(10, 0, 0);
    expect(50, 1, 3);
    pthread_t worker;
    if (pthread_create(&worker, NULL, reader, NULL)) return 2;
    while (!ready) {}
    for (int i = 0; i < 50000; ++i) {
        CHECK(o2n_spanset_add(s, (O2nSpan){10, 20, 7, i}));
        CHECK(o2n_spanset_drop(s, 7) == 1);
    }
    stop = true;
    CHECK(!pthread_join(worker, NULL));
    const uint64_t overlaps[][2] = {{49,51},{59,61},{51,55},{50,60},{45,65}};
    for (unsigned i = 0; i < 5; ++i) {
        *s = (O2nSpanSet){0};
        CHECK(o2n_spanset_add(s, (O2nSpan){50, 60, 3, 0}));
        CHECK(!o2n_spanset_add(s, (O2nSpan){overlaps[i][0], overlaps[i][1], 4, 0}));
        CHECK(s->lost);
        expect(50, -1, 0);
        o2n_spanset_drop(s, 3);
        expect(0, -1, 0);
    }
    *s = (O2nSpanSet){0};
    for (unsigned i = 0; i < O2N_SPANSET_CAP; ++i)
        CHECK(o2n_spanset_add(s, (O2nSpan){i, i+1, i, 0}));
    expect(O2N_SPANSET_CAP-1, 1, O2N_SPANSET_CAP-1);
    CHECK(!o2n_spanset_add(s, (O2nSpan){9000, 9001, 0, 0}) && s->lost);
    expect(1, -1, 0);
    if (failures) return 1;
    puts("SPANSET_PASS");
}
