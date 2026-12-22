/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/spin.h"

#define O2N_SLAB_PAGE_SHIFT 16
#define O2N_SLAB_PAGE       (1u << O2N_SLAB_PAGE_SHIFT)
#define O2N_SLAB_MIN_SHIFT  4
#define O2N_SLAB_CLASSES    (O2N_SLAB_PAGE_SHIFT - O2N_SLAB_MIN_SHIFT)
#define O2N_SLAB_MAX_PAGES  8192u

typedef struct {
    O2nSpin lock;
    uint8_t *base;
    uint32_t pages;
    uint32_t used_pages;
    uint64_t in_use;
    uint64_t peak;
    uint64_t fails;
    void *free_list[O2N_SLAB_CLASSES];
    uint8_t kind[O2N_SLAB_MAX_PAGES];
    uint32_t run[O2N_SLAB_MAX_PAGES];
} O2nSlab;

bool o2n_slab_init(O2nSlab *s, void *base, size_t size);
bool o2n_slab_grow(O2nSlab *s, size_t size);
size_t o2n_slab_trim(O2nSlab *s, size_t step);
void *o2n_slab_alloc(O2nSlab *s, size_t align, size_t size);
void o2n_slab_free(O2nSlab *s, void *p);
size_t o2n_slab_size(O2nSlab *s, const void *p);
bool o2n_slab_owns(const O2nSlab *s, const void *p);
