// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// The list of a start's reads (src/common/readplan.c):
//   cc -Iinclude tests/test_readplan.c src/common/readplan.c -o t && ./t
#include <o2n/readplan.h>
#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed %s\n", __LINE__, #expr); \
    ++failures; \
} } while (0)

static O2nReadPiece piece[O2N_READPLAN_MAX];
static uint16_t order[O2N_READPLAN_MAX];

int main(void)
{
    O2nReadPlan p = {.piece = piece};
    const uint64_t far = UINT64_C(5) << 30;
    o2n_readplan_add(&p, 1000, 500);
    o2n_readplan_add(&p, 1500, 500);          /* goes on */
    o2n_readplan_add(&p, far, 4096);          /* elsewhere */
    o2n_readplan_add(&p, 1000, 500);          /* twice */
    o2n_readplan_add(&p, 60000, 100);         /* a small gap */
    o2n_readplan_add(&p, 500, 100);           /* before */
    CHECK(p.count == 2 && piece[0].off == 500 && piece[0].len == 59600 && piece[0].used == 1700);
    CHECK(piece[1].off == far && piece[1].len == 4096);
    o2n_readplan_add(&p, 0, 0);
    o2n_readplan_add(&p, 0, O2N_READPLAN_PIECE + 1);
    CHECK(p.count == 2);
    o2n_readplan_add(&p, 400000, 1000);       /* too far for the first */
    CHECK(p.count == 3);
    o2n_readplan_add(&p, 500, O2N_READPLAN_PIECE); /* longer than a piece together with it */
    CHECK(p.count == 3 || piece[3].len == O2N_READPLAN_PIECE);
    for (uint32_t i = 0; i < p.count; i++) CHECK(piece[i].len <= O2N_READPLAN_PIECE);

    O2nReadPlanHeader h = {{'P','K','R','1'}, p.count, 77, 123};
    const size_t size = sizeof h + p.count * sizeof *piece;
    CHECK(o2n_readplan_ok(&h, piece, size, 77, far + 4096));
    CHECK(!o2n_readplan_ok(&h, piece, size, 78, far + 4096));
    CHECK(!o2n_readplan_ok(&h, piece, size - 1, 77, far + 4096));
    CHECK(!o2n_readplan_ok(&h, piece, size, 77, far + 4095));
    h.count = O2N_READPLAN_MAX + 1;
    CHECK(!o2n_readplan_ok(&h, piece, size, 77, far + 4096));

    uint32_t n = 0, seed = 1;                 /* find against looking at each */
    for (; n < 3000; n++) {
        seed = seed * 1103515245u + 12345u;
        piece[n] = (O2nReadPiece){(uint64_t)(seed >> 8) * 7, 1 + seed % O2N_READPLAN_PIECE, 1};
    }
    o2n_readplan_sort(piece, n, order);
    for (uint32_t i = 1; i < n; i++) CHECK(piece[order[i - 1]].off <= piece[order[i]].off);
    for (uint32_t k = 0; k < 3000; k++) {
        seed = seed * 1103515245u + 12345u;
        const O2nReadPiece *s = &piece[seed % n];
        const uint64_t off = s->off + (seed >> 5) % s->len, len = 1 + (seed >> 3) % 5000;
        const uint32_t from = (seed >> 7) % n;
        int want = -1;
        for (uint32_t i = from; i < n && want < 0; i++)
            if (piece[i].off <= off && off + len <= piece[i].off + piece[i].len) want = (int)i;
        CHECK(o2n_readplan_find(piece, n, order, from, off, len) == want);
    }
    p.count = 0; p.full = false;
    for (uint32_t i = 0; i < O2N_READPLAN_MAX + 5; i++) o2n_readplan_add(&p, (uint64_t)i << 24, 10);
    CHECK(p.count == O2N_READPLAN_MAX && p.full);
    if (failures) return 1;
    puts("READPLAN_PASS");
    return 0;
}
