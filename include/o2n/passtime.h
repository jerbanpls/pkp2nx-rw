/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Where the GPU time of a frame goes: per kind of pass, and per pair of shaders within a pass. The counting is separate from the GPU so that the host can test it. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* table sizes and the special entries */
#define O2N_PT_SHAPES 250u
#define O2N_PT_NONE 0u
#define O2N_PT_OTHER 1u
#define O2N_PT_LATE 2u
#define O2N_PT_FIRST 3u
#define O2N_PT_PS 8u                 /* shaders listed per pass */
#define O2N_PT_VP_BUCKETS 11u
#define O2N_PT_FROM_UNSHOWN 0x80u
#define O2N_DT_ENTRIES 512u          /* draw table */
#define O2N_DT_NONE 0xFFFFu

/* hardware counters read for a pass */
enum {
    O2N_PT_CTR_VS = 0,
    O2N_PT_CTR_FS,
    O2N_PT_CTR_VERTS,
    O2N_PT_CTR_PRIMS,
    O2N_PT_CTR_CLIP_IN,
    O2N_PT_CTR_CLIP_OUT,
    O2N_PT_CTRS
};

/* what a time stamp marks */
enum {
    O2N_PT_SUBMIT_START = 0,
    O2N_PT_BIND = 1,
    O2N_PT_SUBMIT_END = 2
};

/* why a pass began */
enum {
    O2N_PT_FROM_SUBMIT = 0,
    O2N_PT_FROM_SPLIT = 1,
    O2N_PT_FROM_RESUME = 2
};

/* counters read for a draw entry */
enum {
    O2N_DT_CTR_VS = 0,
    O2N_DT_CTR_FS,
    O2N_DT_CTRS
};

/* what makes two passes the same kind */
typedef struct {
    uint32_t w;                      /* target size */
    uint32_t h;
    uint32_t cfmt;                   /* colour format */
    uint32_t dfmt;                   /* depth format */
    uint32_t ncolor;                 /* colour targets */
    uint32_t nth;                    /* which of its kind in the frame */
    uint64_t cs;                     /* compute shader */
} O2nPassShape;

typedef struct {
    /* the sums of one kind */
    O2nPassShape shape;
    bool used;
    uint64_t last;                   /* frame it was last seen */
    uint64_t ticks, binds, draws, dispatches, barriers, clears, copies; /* time and counts */
    uint64_t ps_key[O2N_PT_PS], ps_n[O2N_PT_PS]; /* pixel shaders */
    uint64_t vs_key[O2N_PT_PS], vs_n[O2N_PT_PS]; /* vertex shaders */
    uint8_t ps_hint, vs_hint;        /* where to look first */
    uint64_t groups;                 /* dispatched */
    uint64_t ctr[O2N_PT_CTRS];
    uint32_t vp_min_w, vp_min_h, vp_max_w, vp_max_h; /* viewports seen */
    uint32_t vp_hist[O2N_PT_VP_BUCKETS];
    uint32_t sz_min_w, sz_min_h, sz_max_w, sz_max_h; /* sizes merged into it */
} O2nPassEnt;

typedef struct {
    /* the pass table */
    O2nPassEnt e[O2N_PT_SHAPES];
    uint64_t key[O2N_PT_SHAPES];
} O2nPassTable;

typedef struct {
    /* one pair of shaders in a pass */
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
    /* the draw table */
    O2nDrawEnt e[O2N_DT_ENTRIES];
    uint64_t frames;                 /* frames summed */
    uint64_t busy;                   /* GPU time of them */
    uint64_t lost;                   /* draws without an entry */
} O2nDrawTable;

typedef struct {
    /* the draw entries of one pass added up */
    uint8_t pass;
    uint32_t entries;
    uint64_t ticks;
    uint64_t draws;
    uint64_t ctr[O2N_DT_CTRS];
} O2nDrawPassSum;

/* The stamps of one frame, in the order they were put into the command lists. A stamp
   is 0 until the GPU has written it. */
typedef struct {
    uint32_t n;
    const uint64_t *ts;
    const uint8_t *kind;             /* what each marks */
    const uint8_t *pass;             /* whose time ends at it */
    const uint8_t *from;             /* at the start of a submit: why it began */
    const uint64_t *const *ctr;      /* counters read with each, NULL without; one may be NULL too */
} O2nPassStamps;

/* The same with a stamp at each draw. */
typedef struct {
    uint32_t n;
    const uint64_t *ts;
    const bool *start;               /* the first of a submit */
    const uint16_t *draw;            /* the entry whose time begins at it */
    const uint64_t *const *ctr;
} O2nDrawStamps;

/* the submits whose stamps are all there and in order */
typedef struct {
    uint64_t busy;
    uint64_t end;                    /* of the last one */
    uint32_t submits;
} O2nPassTime;

/* the GPU without work, by why the next submit came no sooner */
typedef struct {
    uint64_t split, split_unshown;   /* we cut the list; those before the frame was shown */
    uint64_t late;                   /* the game submitted late */
    uint64_t first;                  /* start of the first submit */
} O2nPassGaps;

/* ---- passes ---- */
void o2n_pt_init(O2nPassTable *t);
uint32_t o2n_pt_find(O2nPassTable *t, const O2nPassShape *s,
                     uint64_t frame, uint64_t keep_after);
uint32_t o2n_pt_merge_sizes(O2nPassTable *t, uint64_t keep_after);
/* count work in pass i */
void o2n_pt_draw(O2nPassTable *t, uint32_t i, uint64_t key);
void o2n_pt_draw_vs(O2nPassTable *t, uint32_t i, uint64_t key);
void o2n_pt_dispatch(O2nPassTable *t, uint32_t i, uint64_t groups);
void o2n_pt_draw_vp(O2nPassTable *t, uint32_t i, uint32_t w, uint32_t h);
/* Gives the time between stamps to passes. False, and nothing counted, while the last
   stamp is not written: ask again. */
bool o2n_pt_charge(O2nPassTable *t, const O2nPassStamps *s, O2nPassTime *out);
/* time not inside any pass */
O2nPassGaps o2n_pt_gaps(const O2nPassStamps *s);
uint32_t o2n_pt_order(const O2nPassTable *t, uint16_t *order, uint32_t max); /* most time first */
void o2n_pt_reset(O2nPassTable *t);

/* ---- draws ---- */
void o2n_dt_init(O2nDrawTable *t);
uint16_t o2n_dt_find(O2nDrawTable *t, uint8_t pass, uint64_t vs,
                     uint64_t ps, uint64_t frame);
/* As o2n_pt_charge; the sums are in the table. */
bool o2n_dt_charge(O2nDrawTable *t, const O2nDrawStamps *s);
uint32_t o2n_dt_order(const O2nDrawTable *t, uint16_t *order, uint32_t max); /* most time first */
void o2n_dt_reset(O2nDrawTable *t, uint64_t keep_after); /* drop old ones */
uint32_t o2n_dt_by_pass(const O2nDrawTable *t, O2nDrawPassSum out[256], uint64_t *all);

/* the GPU counts at 614.4 MHz: 625 ns are 384 ticks */
static inline uint64_t o2n_gpu_ticks_to_ns(uint64_t t) {
    return (t / 384ull) * 625ull + ((t % 384ull) * 625ull) / 384ull;
}
