/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Where the GPU time of a frame goes: per kind of pass, and per pair of shaders within a pass. The counting is separate from the GPU so that the host can test it. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* table sizes */
enum {
    O2N_PT_SHAPES = 250,       /* entries for passes; one is named in a byte */
    O2N_PT_PS = 8,             /* shaders of a sort kept for each */
    O2N_PT_VP_BUCKETS = 11,    /* viewport widths: ten tenths of the target's, and all of it */
    O2N_DT_ENTRIES = 512,      /* entries for draws */
    O2N_DT_NONE = 0xFFFF       /* in place of a draw entry's number: none */
};

/* The entries of the pass table that stand for no shape; shapes are listed from
   O2N_PT_FIRST on. */
enum {
    O2N_PT_NONE,   /* time before the first bind of a submit */
    O2N_PT_OTHER,  /* passes that found no entry */
    O2N_PT_LATE,   /* a frame that ran out of marks */
    O2N_PT_FIRST
};

/* hardware counters read for a pass */
enum {
    O2N_PT_CTR_VS = 0,
    O2N_PT_CTR_FS,
    O2N_PT_CTR_VERTS,   /* fed in */
    O2N_PT_CTR_PRIMS,
    O2N_PT_CTR_CLIP_IN, /* primitives before and after clipping */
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
    O2N_PT_FROM_RESUME = 2,
    O2N_PT_FROM_UNSHOWN = 0x80 /* with one of these: the frame was not shown yet */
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
    uint32_t w, h;
} O2nExtent;

/* The smallest and the largest of the sizes seen, by area; all 0 while none was. */
typedef struct {
    O2nExtent min, max;
} O2nExtentRange;

typedef struct {
    /* the sums of one kind */
    O2nPassShape shape;
    bool used;
    uint64_t last;                   /* frame it was last seen */
    uint64_t ticks;                  /* GPU time */
    uint64_t draws, dispatches, binds, clears, copies, barriers;
    /* the shaders of most draws, and votes for each */
    uint64_t ps_key[O2N_PT_PS], ps_n[O2N_PT_PS];
    uint64_t vs_key[O2N_PT_PS], vs_n[O2N_PT_PS];
    uint8_t ps_hint, vs_hint;        /* where to look first */
    uint64_t groups;                 /* dispatched */
    uint64_t ctr[O2N_PT_CTRS];
    O2nExtentRange viewports;        /* seen */
    uint32_t vp_hist[O2N_PT_VP_BUCKETS]; /* draws by viewport width */
    O2nExtentRange sizes;            /* of the targets merged into it */
} O2nPassEnt;

typedef struct {
    /* the pass table */
    uint64_t key[O2N_PT_SHAPES];     /* of each entry's shape, 0: free */
    O2nPassEnt e[O2N_PT_SHAPES];
} O2nPassTable;

/* what makes two draws one entry: a pair of shaders in a pass */
typedef struct {
    uint8_t pass;
    uint64_t vs, ps;
} O2nDrawKind;

typedef struct {
    bool used;
    O2nDrawKind kind;
    uint64_t last;
    uint64_t ticks;
    uint64_t draws;
    uint64_t ctr[O2N_DT_CTRS];
} O2nDrawEnt;

typedef struct {
    /* the draw table */
    O2nDrawEnt e[O2N_DT_ENTRIES];
    uint64_t frames;                 /* frames summed */
    uint64_t marks;                  /* time stamps in them */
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

/* The draws by pass, the pass with the most GPU time first. */
typedef struct {
    uint32_t count;
    uint64_t ticks;                  /* of all of them */
    O2nDrawPassSum pass[256];
} O2nDrawPasses;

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
/* The entry of a pass, a new one if need be. For that an entry last seen before keep_after
   may go; without room it is another size of the pass, or O2N_PT_OTHER. */
uint32_t o2n_pt_find(O2nPassTable *t, const O2nPassShape *s,
                     uint64_t frame, uint64_t keep_after);
/* One entry for passes that differ in size only, where the older one was last seen before
   keep_after; how many went. */
uint32_t o2n_pt_merge_sizes(O2nPassTable *t, uint64_t keep_after);
/* count work in pass i */
void o2n_pt_draw(O2nPassTable *t, uint32_t i, uint64_t key);    /* a draw, with its pixel shader */
void o2n_pt_draw_vs(O2nPassTable *t, uint32_t i, uint64_t key); /* the same draw's vertex shader */
void o2n_pt_draw_vp(O2nPassTable *t, uint32_t i, uint32_t w, uint32_t h); /* and viewport */
void o2n_pt_dispatch(O2nPassTable *t, uint32_t i, uint64_t groups);
/* Gives the time between stamps to passes. False, and nothing counted, while the last
   stamp is not written: ask again. */
bool o2n_pt_charge(O2nPassTable *t, const O2nPassStamps *s, O2nPassTime *out);
/* time not inside any pass */
O2nPassGaps o2n_pt_gaps(const O2nPassStamps *s);
uint32_t o2n_pt_order(const O2nPassTable *t, uint16_t *order, uint32_t max); /* most time first */
void o2n_pt_reset(O2nPassTable *t); /* the sums start again, the passes stay listed */

/* ---- draws ---- */
void o2n_dt_init(O2nDrawTable *t);
/* The entry of such a draw, a new one if need be; O2N_DT_NONE: the table is full. */
uint16_t o2n_dt_find(O2nDrawTable *t, const O2nDrawKind *kind, uint64_t frame);
/* As o2n_pt_charge; the sums are in the table. */
bool o2n_dt_charge(O2nDrawTable *t, const O2nDrawStamps *s);
uint32_t o2n_dt_order(const O2nDrawTable *t, uint16_t *order, uint32_t max); /* most time first */
void o2n_dt_reset(O2nDrawTable *t, uint64_t keep_after); /* entries seen before it are free again */
void o2n_dt_by_pass(const O2nDrawTable *t, O2nDrawPasses *out);

/* the GPU counts at 614.4 MHz: 625 ns are 384 ticks */
static inline uint64_t o2n_gpu_ticks_to_ns(uint64_t t) {
    return (t / 384ull) * 625ull + ((t % 384ull) * 625ull) / 384ull;
}
