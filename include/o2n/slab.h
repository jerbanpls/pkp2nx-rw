/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* A small allocator over one block of memory: powers of two within a page, whole pages for the larger. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/spin.h"

/* sizes */
#define O2N_SLAB_MIN_SHIFT  4                /* 16 bytes */
#define O2N_SLAB_PAGE_SHIFT 16               /* 64 KiB: 512 MiB in all */
#define O2N_SLAB_PAGE       ((size_t)1 << O2N_SLAB_PAGE_SHIFT)
#define O2N_SLAB_MAX_PAGES  8192u
#define O2N_SLAB_CLASSES    (O2N_SLAB_PAGE_SHIFT - O2N_SLAB_MIN_SHIFT) /* up to half a page */

typedef struct {
    O2nSpin lock;                    /* one for all */
    uint8_t *base;                   /* the block */
    uint32_t pages;                  /* its pages */
    uint32_t used_pages;             /* handed out */
    uint64_t in_use;                 /* bytes */
    uint64_t peak;                   /* most bytes */
    uint64_t fails;                  /* refused */
    void *free_list[O2N_SLAB_CLASSES]; /* free blocks of each size */
    uint8_t kind[O2N_SLAB_MAX_PAGES];  /* 0 free, size class + 1, or part of a large block */
    uint32_t run[O2N_SLAB_MAX_PAGES];  /* at a large block's first page: how many it has */
} O2nSlab;

/* ---- the block: set up, grow, give pages at the end back ---- */
bool o2n_slab_init(O2nSlab *s, void *base, size_t size);
bool o2n_slab_grow(O2nSlab *s, size_t size);
size_t o2n_slab_trim(O2nSlab *s, size_t step);
/* ---- allocations ---- */
void *o2n_slab_alloc(O2nSlab *s, size_t align, size_t size);
/* false: p is not in the block, and belongs to someone else */
bool o2n_slab_free(O2nSlab *s, void *p);
/* whether p is in the block */
bool o2n_slab_owns(const O2nSlab *s, const void *p);
