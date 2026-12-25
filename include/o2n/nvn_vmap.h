/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

/* What a virtual pool is mapped in: the large pages of the Switch 1's GPU. */
#define O2N_VMAP_PAGE 0x10000ull
/* The storage class NVN gives buffers and all textures without a page kind of
   their own. */
#define O2N_NVN_CLASS_DEFAULT 0x100u

enum {
    /* o2n_cpuaddr_in_pool: where n bytes from a CPU address on lie */
    O2N_CPUADDR_OUT, /* they do not start in the pool */
    O2N_CPUADDR_IN,
    O2N_CPUADDR_CROSS /* they start in it and end behind it */
};

typedef struct {
    uint64_t voff, size;
    uint64_t poff;
    uint32_t pslot;
    uint32_t kind;
} O2nVmapRun;

/* Why a mapping of size bytes at voff of a virtual pool of vsize bytes, out of
   poff of a pool of psize bytes (has_phys), is not made; NULL: it is. */
const char *o2n_vmap_refusal(int64_t voff, uint64_t size, uint64_t vsize,
                             bool has_phys, int64_t poff, uint64_t psize);
/* Whether a run has bytes in [lo, hi). */
bool o2n_vmap_overlaps(const O2nVmapRun *r, uint64_t lo, uint64_t hi);
/* What is left of a run without [lo, hi). */
typedef struct {
    uint32_t n;
    O2nVmapRun run[2];
} O2nVmapRest;
O2nVmapRest o2n_vmap_cut(const O2nVmapRun *r, uint64_t lo, uint64_t hi);
/* The storage class of a texture: as NVN tells it, and the raw page kind. */
uint32_t o2n_nvn_storage_class(uint32_t format, uint32_t flags, uint32_t target);
uint32_t o2n_nvn_raw_storage_class(uint32_t format, uint32_t flags);
bool o2n_nvn_class_known(int32_t storage_class); /* one that NVN gives out */
uint32_t o2n_cpuaddr_in_pool(uint64_t a, uint64_t n,
                             uint64_t cpu, uint64_t size, uint64_t *off);
uint64_t o2n_copy_extent(int32_t width, int32_t height, int32_t depth,
                         uint32_t bw, uint32_t bh, uint32_t bpb,
                         int64_t row, int64_t image);
