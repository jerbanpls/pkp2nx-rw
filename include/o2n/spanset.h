/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#ifndef O2N_SPANSET_H
#define O2N_SPANSET_H

#include <stdbool.h>
#include <stdint.h>

/* A set of address ranges with a tag each, read without a lock while one writer changes it. */
enum { O2N_SPANSET_CAP = 4096 }; /* ranges it has room for */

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
    O2nSpan e[O2N_SPANSET_CAP];      /* by address, none over another */
} O2nSpanSet;

/* ---- writer ---- */
/* false: no room, or it meets one that is there; the set is lost then */
bool o2n_spanset_add(O2nSpanSet *s, O2nSpan span);
/* all with this tag; how many there were */
uint32_t o2n_spanset_drop(O2nSpanSet *s, uint32_t tag);
/* ---- readers ---- */
typedef struct {
    int found;                       /* 1; 0: none has the address; -1: not known */
    O2nSpan span;                    /* for 0 all 0, for -1 not set */
} O2nSpanAnswer;
O2nSpanAnswer o2n_spanset_find(const O2nSpanSet *s, uint64_t address);

#endif
