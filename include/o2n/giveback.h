/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/commit.h"

#define O2N_GB_SHIFT 16
#define O2N_GB_CHUNK (1ull << O2N_GB_SHIFT)
#define O2N_GB_KEEP_MAX 2048u
#define O2N_GB_KEEP_RUN (16u * O2N_GB_CHUNK)

typedef struct {
    uint64_t base;
    uint64_t size;
    uint64_t *bits;
    uint64_t out;
    uint64_t peak;
    uint64_t given;
    uint64_t taken;
    uint64_t faults;
    uint32_t own;
    uint32_t pad;
    uint64_t reclaimed;
    uint64_t *dropped;
    uint64_t drop_bytes;
} O2nGiveback;

_Static_assert(offsetof(O2nGiveback, base) == 0x00 &&
               offsetof(O2nGiveback, size) == 0x08 &&
               offsetof(O2nGiveback, bits) == 0x10 &&
               offsetof(O2nGiveback, out) == 0x18 &&
               offsetof(O2nGiveback, taken) == 0x30 &&
               offsetof(O2nGiveback, faults) == 0x38 &&
               offsetof(O2nGiveback, own) == 0x40,
               "O2nGiveback assembly offsets");
_Static_assert(O2N_GB_SHIFT == 16, "O2N_GB_SHIFT");

typedef struct {
    uint32_t (*unmap)(uint64_t addr, uint64_t size);
    uint32_t (*map)(uint64_t addr, uint64_t size);
    int (*all_zero)(const void *p, size_t n);
} O2nGbOps;

typedef struct {
    uint64_t addr;
    uint64_t size;
    uint64_t hash;
} O2nGbKept;

typedef struct {
    O2nGbKept e[O2N_GB_KEEP_MAX];
    uint32_t n;
    uint64_t bytes;
    uint64_t pushed;
    uint64_t *bits;
    uint64_t *reused;
    uint64_t *lost;
} O2nGbKeep;

typedef uint64_t (*O2nGbHashFn)(const void *p, size_t n);

extern O2nGbKeep g_o2n_gb_keep;
extern O2nGiveback g_o2n_gb;

size_t o2n_gb_words(uint64_t size);
bool o2n_gb_init(O2nGiveback *g, uint64_t base, uint64_t size, uint64_t *bits);
bool o2n_gb_is_out(const O2nGiveback *g, uint64_t addr);
uint64_t o2n_gb_out(const O2nGiveback *g, uint64_t addr, uint64_t size);
uint64_t o2n_gb_give(O2nGiveback *g, uint64_t addr, uint64_t size, const O2nGbOps *ops);
uint64_t o2n_gb_drop(O2nGiveback *g, uint64_t addr, uint64_t size, const O2nGbOps *ops);
uint64_t o2n_gb_drop_check(const O2nGiveback *g, uint64_t addr, uint64_t size);
uint32_t o2n_gb_back(O2nGiveback *g, uint64_t addr, uint64_t size, const O2nGbOps *ops);
O2nReclaimResult o2n_gb_reclaim(O2nGiveback *g, uint64_t addr, uint64_t size,
                                const O2nReclaimOps *ops);
uint64_t o2n_gb_forget(O2nGiveback *g, uint64_t addr, uint64_t size);
uint64_t o2n_gb_hash(const void *p, size_t n);
uint64_t o2n_gb_keep(O2nGbKeep *k, const O2nGiveback *g, uint64_t addr,
                     uint64_t size, O2nGbHashFn hash);
void o2n_gb_keep_remove(O2nGbKeep *k, const O2nGiveback *g, uint32_t i);
uint64_t o2n_gb_kept_check(const O2nGbKeep *k, const O2nGiveback *g,
                           uint64_t addr, uint64_t size);
uint64_t o2n_gb_keep_made_over(O2nGbKeep *k, const O2nGiveback *g,
                               uint64_t addr, uint64_t size, uint64_t *lost);
bool o2n_gb_kept_reused(const O2nGbKeep *k, const O2nGiveback *g,
                        uint64_t addr, uint64_t size);
bool o2n_gb_is_lost(const O2nGbKeep *k, const O2nGiveback *g, uint64_t addr);
void o2n_gb_keep_forget(O2nGbKeep *k, const O2nGiveback *g,
                        uint64_t addr, uint64_t size);
O2nReclaimResult o2n_gb_reclaim_kept(O2nGbKeep *k, O2nGiveback *g,
                                     const O2nGbKept *e,
                                     const O2nReclaimOps *ops,
                                     O2nGbHashFn hash);
bool o2n_nvn_kept_trylock(void);
void o2n_nvn_kept_unlock(void);
void o2n_nvn_kept_given(uint64_t n);
void o2n_nvn_gb_forget(uint64_t addr, uint64_t size);
bool o2n_nvn_gb_ready(void);
