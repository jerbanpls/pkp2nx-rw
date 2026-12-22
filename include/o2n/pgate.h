/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define O2N_PGATE_KMAX 4u
#define O2N_PGATE_FRAME_US 16667u
#define O2N_PGATE_LAG_US (2u * O2N_PGATE_FRAME_US)
#define O2N_PGATE_HITCH_US (3u * O2N_PGATE_FRAME_US)
#define O2N_PGATE_SPARE_N 60u
#define O2N_PGATE_SETTLE_N 3u
#define O2N_PGATE_SPARE_MAX (32u * O2N_PGATE_SPARE_N)
#define O2N_PGATE_KEEP_MAX 32u
#define O2N_STEPS_GAP_US (8u * O2N_PGATE_FRAME_US)
#define O2N_STEPS_ASK_NOW 1u
#define O2N_STEPS_ASK_ONE 2u
#define O2N_REPEAT_SLOTS 1024u
#define O2N_REPEAT_PROBE 8u

typedef struct {
    uint32_t since;
    uint32_t last_group;
    uint64_t frames;
    uint64_t shown;
    uint64_t waited;
    uint64_t forced;
} O2nPgateFrames;

typedef struct {
    uint32_t k;
    uint32_t k_min;
    uint32_t k_max;
    uint32_t spare;
    uint32_t spare_need;
    uint32_t settle;
    uint32_t since_down;
    int64_t lag_us;
    uint64_t ups;
    uint64_t downs;
    uint64_t groups;
    uint64_t hitches;
} O2nPgateCtl;

typedef struct {
    uint32_t k_min;
    uint32_t k_max;
    int32_t carry_us;
    uint64_t frames;
    uint64_t steps;
    uint64_t gaps;
    uint64_t by_k[O2N_PGATE_KMAX + 1u];
} O2nSteps;

typedef struct {
    int32_t count;
    bool shrunk;
} O2nSgtCount;

typedef struct {
    uint64_t key;
    uint32_t last;
    uint32_t streak;
} O2nRepeatEntry;

typedef struct {
    O2nRepeatEntry e[O2N_REPEAT_SLOTS];
} O2nRepeat;

uint32_t o2n_pgate_k_max(uint32_t k_max);
uint32_t o2n_pgate_k_min(uint32_t fps_limit, uint32_t k_max);
bool o2n_pgate_frame(O2nPgateFrames *f, uint32_t k, bool own);
void o2n_pgate_restart(O2nPgateFrames *f);
void o2n_pgate_ctl_init(O2nPgateCtl *c, uint32_t fps_limit, uint32_t k_max);
uint32_t o2n_pgate_ctl_note(O2nPgateCtl *c, uint32_t group, uint64_t took_us, uint64_t need_us);
uint32_t o2n_pgate_ctl_note_fewer(O2nPgateCtl *c, uint32_t group, uint64_t took_us,
                                  uint64_t need_us, uint64_t fewer_us);
void o2n_steps_init(O2nSteps *s, uint32_t fps_limit, uint32_t k_max);
uint32_t o2n_steps_next(O2nSteps *s, uint64_t took_us);
int o2n_sgt_step(O2nSgtCount *c, uint64_t ns, uint64_t over, uint64_t under,
                 uint32_t over_n, uint32_t under_n);
uint64_t o2n_repeat_hash(const void *p, uint32_t n, uint64_t seed);
bool o2n_repeat_seen(O2nRepeat *r, uint64_t key, uint32_t gen);
uint32_t o2n_repeat_streak(const O2nRepeat *r, uint64_t key, uint32_t gen);
uint32_t o2n_repeat_age(const O2nRepeat *r, uint64_t key, uint32_t gen);
