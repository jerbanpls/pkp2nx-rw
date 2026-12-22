/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#ifndef O2N_SPANSET_H
#define O2N_SPANSET_H

#include <stdbool.h>
#include <stdint.h>

/* A set of address ranges with a tag each, read without a lock while one writer changes it. */
#define O2N_SPANSET_CAP 4096u

typedef struct {
    uint64_t lo;                     /* first address */
    uint64_t hi;                     /* past the last */
    uint32_t tag;                    /* whose it is */
    uint32_t aux;                    /* a number of the owner's */
} O2nSpan;

typedef struct {
    uint32_t seq;                    /* odd while being written */
    uint32_t n;                      /* ranges */
    uint32_t lost;                   /* refused when full */
    uint32_t pad;
    O2nSpan e[O2N_SPANSET_CAP];
} O2nSpanSet;

/* ---- writer ---- */
bool o2n_spanset_add(O2nSpanSet *s, uint64_t lo, uint64_t hi, uint32_t tag, uint32_t aux);
uint32_t o2n_spanset_drop(O2nSpanSet *s, uint32_t tag);
/* ---- readers ---- */
int o2n_spanset_find(const O2nSpanSet *s, uint64_t a, uint32_t *tag);
int o2n_spanset_find_span(const O2nSpanSet *s, uint64_t a, O2nSpan *out);

#endif
