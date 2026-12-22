// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/readplan.h>

#include <string.h>

/* A read joins one of the last OPEN pieces if at most GAP bytes lie between. */
#define OPEN 16u
#define GAP (128u << 10)

void o2n_readplan_add(O2nReadPlan *p, uint64_t off, uint64_t size)
{
    const uint64_t end = off + size;
    if (!size || size > O2N_READPLAN_PIECE)
        return; /* a large read is fast by itself */
    const uint32_t oldest = p->count > OPEN ? p->count - OPEN : 0;
    for (uint32_t i = p->count; i > oldest; i--) {
        O2nReadPiece *s = &p->piece[i - 1];
        const uint64_t s_end = s->off + s->len;
        const uint64_t lo = off < s->off ? off : s->off, hi = end > s_end ? end : s_end;
        if (off > s_end + GAP || s->off > end + GAP || hi - lo > O2N_READPLAN_PIECE)
            continue;
        s->off = lo;
        s->len = (uint32_t)(hi - lo);
        s->used += (uint32_t)size;
        return;
    }
    if (p->count == O2N_READPLAN_MAX) {
        p->full = true;
        return;
    }
    p->piece[p->count++] = (O2nReadPiece){off, (uint32_t)size, (uint32_t)size};
}

bool o2n_readplan_ok(const O2nReadPlanHeader *h, const O2nReadPiece *piece, size_t file_size,
                     uint64_t key, uint64_t image_size)
{
    if (file_size < sizeof *h || memcmp(h->magic, "PKR1", 4) || h->key != key || !h->count ||
        h->count > O2N_READPLAN_MAX || file_size != sizeof *h + h->count * sizeof *piece)
        return false;
    for (uint32_t i = 0; i < h->count; i++) {
        if (!piece[i].len || piece[i].len > O2N_READPLAN_PIECE || piece[i].off > image_size ||
            piece[i].len > image_size - piece[i].off)
            return false;
    }
    return true;
}

void o2n_readplan_sort(const O2nReadPiece *piece, uint32_t count, uint16_t *order)
{
    for (uint32_t i = 0; i < count; i++)
        order[i] = (uint16_t)i;
    for (uint32_t gap = count / 2; gap; gap /= 2) {
        for (uint32_t i = gap; i < count; i++) {
            const uint16_t v = order[i];
            uint32_t j = i;
            for (; j >= gap && piece[order[j - gap]].off > piece[v].off; j -= gap)
                order[j] = order[j - gap];
            order[j] = v;
        }
    }
}

int o2n_readplan_find(const O2nReadPiece *piece, uint32_t count, const uint16_t *order,
                      uint32_t from, uint64_t off, uint64_t size)
{
    uint32_t lo = 0, hi = count; /* the first that starts after off */
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (piece[order[mid]].off <= off)
            lo = mid + 1;
        else
            hi = mid;
    }
    int best = -1;
    /* No piece is longer than O2N_READPLAN_PIECE: one that starts further back ends before off. */
    while (lo && piece[order[lo - 1]].off + O2N_READPLAN_PIECE > off) {
        const uint16_t i = order[--lo];
        if (i >= from && off + size <= piece[i].off + piece[i].len && (best < 0 || i < best))
            best = i;
    }
    return best;
}
