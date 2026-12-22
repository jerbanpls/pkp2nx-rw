/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define O2N_PT_SHAPES 250u
#define O2N_PT_NONE 0u
#define O2N_PT_OTHER 1u
#define O2N_PT_LATE 2u
#define O2N_PT_FIRST 3u
#define O2N_PT_PS 8u
#define O2N_PT_VP_BUCKETS 11u
#define O2N_PT_FROM_UNSHOWN 0x80u
#define O2N_DT_ENTRIES 512u
#define O2N_DT_NONE 0xFFFFu

enum {
    O2N_PT_CTR_VS = 0,
    O2N_PT_CTR_FS,
    O2N_PT_CTR_VERTS,
    O2N_PT_CTR_PRIMS,
    O2N_PT_CTR_CLIP_IN,
    O2N_PT_CTR_CLIP_OUT,
    O2N_PT_CTRS
};

enum {
    O2N_PT_SUBMIT_START = 0,
    O2N_PT_BIND = 1,
    O2N_PT_SUBMIT_END = 2
};

enum {
    O2N_PT_FROM_SUBMIT = 0,
    O2N_PT_FROM_SPLIT = 1,
    O2N_PT_FROM_RESUME = 2
};

enum {
    O2N_DT_CTR_VS = 0,
    O2N_DT_CTR_FS,
    O2N_DT_CTRS
};

typedef struct {
    uint32_t w;
    uint32_t h;
    uint32_t cfmt;
    uint32_t dfmt;
    uint32_t ncolor;
    uint32_t nth;
    uint64_t cs;
} O2nPassShape;

typedef struct {
    O2nPassShape shape;
    bool used;
    uint64_t last;
    uint64_t ticks, binds, draws, dispatches, barriers, clears, copies;
    uint64_t ps_key[O2N_PT_PS], ps_n[O2N_PT_PS];
    uint64_t vs_key[O2N_PT_PS], vs_n[O2N_PT_PS];
    uint8_t ps_hint, vs_hint;
    uint64_t groups;
    uint64_t ctr[O2N_PT_CTRS];
    uint32_t vp_min_w, vp_min_h, vp_max_w, vp_max_h;
    uint32_t vp_hist[O2N_PT_VP_BUCKETS];
    uint32_t sz_min_w, sz_min_h, sz_max_w, sz_max_h;
} O2nPassEnt;

typedef struct {
    O2nPassEnt e[O2N_PT_SHAPES];
    uint64_t key[O2N_PT_SHAPES];
} O2nPassTable;

typedef struct {
    bool used;
    uint8_t pass;
    uint64_t vs;
    uint64_t ps;
    uint64_t last;
    uint64_t ticks;
    uint64_t draws;
    uint64_t ctr[O2N_DT_CTRS];
} O2nDrawEnt;

typedef struct {
    O2nDrawEnt e[O2N_DT_ENTRIES];
    uint64_t frames;
    uint64_t busy;
    uint64_t lost;
} O2nDrawTable;

typedef struct {
    uint8_t pass;
    uint32_t entries;
    uint64_t ticks;
    uint64_t draws;
    uint64_t ctr[O2N_DT_CTRS];
} O2nDrawPassSum;

void o2n_pt_init(O2nPassTable *t);
uint32_t o2n_pt_find(O2nPassTable *t, const O2nPassShape *s,
                     uint64_t frame, uint64_t keep_after);
uint32_t o2n_pt_merge_sizes(O2nPassTable *t, uint64_t keep_after);
void o2n_pt_draw(O2nPassTable *t, uint32_t i, uint64_t key);
void o2n_pt_draw_vs(O2nPassTable *t, uint32_t i, uint64_t key);
void o2n_pt_dispatch(O2nPassTable *t, uint32_t i, uint64_t groups);
void o2n_pt_draw_vp(O2nPassTable *t, uint32_t i, uint32_t w, uint32_t h);
bool o2n_pt_charge(O2nPassTable *t, const uint64_t *ts, const uint8_t *kind,
                   const uint8_t *shape, uint32_t n,
                   const uint64_t *const *ctr, uint64_t *busy,
                   uint64_t *end, uint32_t *timed);
void o2n_pt_gaps(const uint64_t *ts, const uint8_t *kind, const uint8_t *from,
                 uint32_t n, uint64_t *split, uint64_t *split_unshown,
                 uint64_t *submit, uint64_t *first);
uint32_t o2n_pt_order(const O2nPassTable *t, uint8_t *order, uint32_t max);
void o2n_pt_reset(O2nPassTable *t);

void o2n_dt_init(O2nDrawTable *t);
uint16_t o2n_dt_find(O2nDrawTable *t, uint8_t pass, uint64_t vs,
                     uint64_t ps, uint64_t frame);
bool o2n_dt_charge(O2nDrawTable *t, const uint64_t *ts, const uint16_t *ent,
                   const bool *start, uint32_t n,
                   const uint64_t *const *ctr, uint64_t *busy);
uint32_t o2n_dt_order(const O2nDrawTable *t, uint16_t *order, uint32_t max);
void o2n_dt_reset(O2nDrawTable *t, uint64_t keep_after);
uint32_t o2n_dt_by_pass(const O2nDrawTable *t, O2nDrawPassSum out[256], uint64_t *all);

static inline uint64_t o2n_gpu_ticks_to_ns(uint64_t t) {
    return (t / 384ull) * 625ull + ((t % 384ull) * 625ull) / 384ull;
}
