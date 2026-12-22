/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define O2N_VMAP_PAGE 0x10000ull
#define O2N_NVN_CLASS_DEFAULT 0x100u

enum {
    O2N_VMAP_OK = 0,
    O2N_VMAP_RANGE,
    O2N_VMAP_ALIGN
};

enum {
    O2N_CPUADDR_OUT = 0,
    O2N_CPUADDR_IN,
    O2N_CPUADDR_CROSS
};

typedef struct {
    uint64_t voff, size;
    uint64_t poff;
    uint32_t pslot;
    uint32_t kind;
} O2nVmapRun;

uint32_t o2n_vmap_check(int64_t voff, uint64_t size, uint64_t vsize,
                        bool has_phys, int64_t poff, uint64_t psize);
const char *o2n_vmap_why(uint32_t rc);
bool o2n_vmap_overlaps(const O2nVmapRun *r, uint64_t lo, uint64_t hi);
uint32_t o2n_vmap_cut(const O2nVmapRun *r, uint64_t lo, uint64_t hi, O2nVmapRun out[2]);
uint32_t o2n_nvn_storage_class(uint32_t nvn_format, uint32_t tex_flags, uint32_t target);
uint32_t o2n_nvn_raw_storage_class(uint32_t nvn_format, uint32_t tex_flags);
uint32_t o2n_vmap_kind(int32_t storage_class, bool *known);
uint32_t o2n_cpuaddr_in_pool(uint64_t a, uint64_t n,
                             uint64_t cpu, uint64_t size, uint64_t *off);
uint64_t o2n_copy_extent(int32_t width, int32_t height, int32_t depth,
                         uint32_t bw, uint32_t bh, uint32_t bpb,
                         int64_t row, int64_t image);
uint32_t o2n_nvn_dk_kind(uint32_t nvn_format, uint32_t tex_flags, uint32_t target);
