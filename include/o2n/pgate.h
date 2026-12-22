/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Frame pacing logic without the GPU: which frames to show under a frame limit, how many game steps to run, and finding repeated work. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* k: screen refreshes per shown frame */
#define O2N_PGATE_KMAX 4u
#define O2N_PGATE_FRAME_US 16667u
#define O2N_PGATE_LAG_US (2u * O2N_PGATE_FRAME_US)
#define O2N_PGATE_HITCH_US (3u * O2N_PGATE_FRAME_US)
/* frames with time to spare before k goes down */
#define O2N_PGATE_SPARE_N 60u
#define O2N_PGATE_SETTLE_N 3u
#define O2N_PGATE_SPARE_MAX (32u * O2N_PGATE_SPARE_N)
#define O2N_PGATE_KEEP_MAX 32u       /* present_gate_keep keys */
#define O2N_STEPS_GAP_US (8u * O2N_PGATE_FRAME_US) /* a longer frame is a pause */
#define O2N_STEPS_ASK_NOW 1u         /* frame_steps questions */
#define O2N_STEPS_ASK_ONE 2u
/* table of repeated work */
#define O2N_REPEAT_SLOTS 1024u
#define O2N_REPEAT_PROBE 8u

/* the frames of a group */
typedef struct {
    uint32_t since;                  /* in this group */
    uint32_t last_group;
    uint64_t frames;                 /* counted */
    uint64_t shown;                  /* presented */
    uint64_t waited;
    uint64_t forced;
} O2nPgateFrames;

/* chooses k from how long frames take */
typedef struct {
    uint32_t k;                      /* now */
    uint32_t k_min;                  /* least allowed */
    uint32_t k_max;
    uint32_t spare;
    uint32_t spare_need;
    uint32_t settle;
    uint32_t since_down;
    int64_t lag_us;                  /* how far behind */
    uint64_t ups;                    /* times raised */
    uint64_t downs;                  /* lowered */
    uint64_t groups;
    uint64_t hitches;
} O2nPgateCtl;

/* frame_steps */
typedef struct {
    uint32_t k_min;
    uint32_t k_max;
    int32_t carry_us;                /* time not yet stepped */
    uint64_t frames;
    uint64_t steps;
    uint64_t gaps;
    uint64_t by_k[O2N_PGATE_KMAX + 1u]; /* frames by steps */
} O2nSteps;

/* a run of frames over or under a limit */
typedef struct {
    int32_t count;
    bool shrunk;
} O2nSgtCount;

/* one piece of work seen */
typedef struct {
    uint64_t key;                    /* its hash */
    uint32_t last;                   /* generation last seen */
    uint32_t streak;                 /* in a row */
} O2nRepeatEntry;

typedef struct {
    O2nRepeatEntry e[O2N_REPEAT_SLOTS];
} O2nRepeat;

/* ---- k and the frames ---- */
uint32_t o2n_pgate_k_max(uint32_t k_max);
uint32_t o2n_pgate_k_min(uint32_t fps_limit, uint32_t k_max);
bool o2n_pgate_frame(O2nPgateFrames *f, uint32_t k, bool own);
void o2n_pgate_restart(O2nPgateFrames *f);
/* ---- the controller: returns k for the next group ---- */
void o2n_pgate_ctl_init(O2nPgateCtl *c, uint32_t fps_limit, uint32_t k_max);
uint32_t o2n_pgate_ctl_note(O2nPgateCtl *c, uint32_t group, uint64_t took_us, uint64_t need_us);
uint32_t o2n_pgate_ctl_note_fewer(O2nPgateCtl *c, uint32_t group, uint64_t took_us,
                                  uint64_t need_us, uint64_t fewer_us);
/* ---- game steps ---- */
void o2n_steps_init(O2nSteps *s, uint32_t fps_limit, uint32_t k_max);
uint32_t o2n_steps_next(O2nSteps *s, uint64_t took_us);
/* scene_gpu_time: below 0 lower, above 0 raise */
int o2n_sgt_step(O2nSgtCount *c, uint64_t ns, uint64_t over, uint64_t under,
                 uint32_t over_n, uint32_t under_n);
/* ---- repeated work ---- */
uint64_t o2n_repeat_hash(const void *p, uint32_t n, uint64_t seed);
bool o2n_repeat_seen(O2nRepeat *r, uint64_t key, uint32_t gen);
uint32_t o2n_repeat_streak(const O2nRepeat *r, uint64_t key, uint32_t gen);
uint32_t o2n_repeat_age(const O2nRepeat *r, uint64_t key, uint32_t gen);
