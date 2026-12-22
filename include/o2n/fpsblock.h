/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The block that the NX-FPS overlays look for in memory, kept up to date for them; and the arithmetic of the frame limit and present pacing. */
#define O2N_FPS_MAGIC 0x465053u
#define O2N_FPS_BLOCK_SIZE 174u
#define O2N_FPS_TICKS 10u

/* offsets of the fields in the block */
#define O2N_FPS_OFF_MAGIC 0u
#define O2N_FPS_OFF_FPS 4u
#define O2N_FPS_OFF_AVG 5u
#define O2N_FPS_OFF_ACTIVE 9u
#define O2N_FPS_OFF_API 14u
#define O2N_FPS_OFF_TICKS 15u
#define O2N_FPS_OFF_DEPTHS 60u
#define O2N_FPS_OFF_VIEWS 108u
#define O2N_FPS_OFF_FRAME 165u

/* render sizes reported */
#define O2N_FPS_RES_SLOTS 8u
#define O2N_FPS_RES_ASK 0xFFFFu
#define O2N_FPS_API_NVN 1u

/* present pacing: frames judged together, the wait aimed at, steps in microseconds */
#define O2N_PACE_WINDOW 30u
#define O2N_PACE_AIM_US 3000u
#define O2N_PACE_LOW_US 1500u
#define O2N_PACE_STEP_US 2000u
#define O2N_PACE_HOLD 90u
#define O2N_PACE_COOL 3u

/* a render size and how often it was bound */
typedef struct {
    uint16_t w;
    uint16_t h;
    uint16_t calls;
} O2nFpsRes;

/* what the block is filled from */
typedef struct {
    uint64_t last;                   /* tick of the last frame */
    uint64_t window;                 /* start of the average */
    double avg;                      /* frames a second */
    uint64_t frame;                  /* frame count */
    uint32_t count;
    uint32_t slot;
    int res_on;
    uint32_t last_vp_w;
    uint32_t last_vp_h;
    O2nFpsRes depths[O2N_FPS_RES_SLOTS];
    O2nFpsRes views[O2N_FPS_RES_SLOTS];
} O2nFpsState;

/* the frame limit */
typedef struct {
    uint64_t next;
    uint64_t interval;
} O2nFpsLimit;

/* present pacing */
typedef struct {
    uint32_t d_us;                   /* sleep now */
    uint32_t min_us;                 /* least wait seen */
    uint32_t n;                      /* frames in the window */
    uint32_t hold;                   /* no increase for so long */
    uint32_t cool;                   /* no halving for so long */
    uint32_t backoffs;               /* halvings */
} O2nPace;

/* how long to sleep before presenting at now */
static inline uint64_t o2n_fps_limit_wait(O2nFpsLimit *l, uint64_t now) {
    if (l->interval == 0u)
        return 0u;
    if (l->next == 0u || now >= l->next + l->interval) {
        l->next = now + l->interval;
        return 0u;
    }
    uint64_t wait = (now < l->next) ? (l->next - now) : 0u;
    l->next += l->interval;
    return wait;
}

/* start a new window */
static inline void o2n_pace_restart(O2nPace *p) {
    p->n = 0u;
}

/* one frame: returns the sleep for the next */
static inline uint32_t o2n_pace_step(O2nPace *p, bool has_wait, uint64_t wait_us,
                                     bool late, uint32_t period_us) {
    if (p->hold > 0u)
        p->hold--;
    if (p->cool > 0u)
        p->cool--;

    if (late || (has_wait && wait_us < O2N_PACE_LOW_US)) {
        if (p->cool == 0u && p->d_us != 0u) {
            p->d_us /= 2u;
            p->backoffs++;
            p->cool = O2N_PACE_COOL;
        }
        p->hold = O2N_PACE_HOLD;
        p->n = 0u;
    } else if (has_wait) {
        uint32_t w = wait_us > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32_t)wait_us;
        if (p->n == 0u || w < p->min_us)
            p->min_us = w;
        p->n++;
        if (p->n >= O2N_PACE_WINDOW) {
            if (p->hold == 0u && p->min_us > O2N_PACE_AIM_US) {
                uint32_t add = (p->min_us - O2N_PACE_AIM_US) / 2u;
                if (add > O2N_PACE_STEP_US)
                    add = O2N_PACE_STEP_US;
                p->d_us += add;
            }
            p->n = 0u;
        }
    }

    uint32_t cap = (period_us / 4u) * 3u;
    if (p->d_us > cap)
        p->d_us = cap;
    return p->d_us;
}

/* ---- the block ---- */
long o2n_fps_find(const uint8_t *mem, size_t len);
void o2n_fps_frame(uint8_t *block, O2nFpsState *st, uint64_t tick, uint64_t hz);
void o2n_fps_bind(O2nFpsState *st, int has_color, uint32_t depth_w, uint32_t depth_h);
void o2n_fps_viewport(O2nFpsState *st, float x, float y, float w, float h);
void o2n_fps_scissor(O2nFpsState *st, int32_t x, int32_t y, int32_t w, int32_t h);
/* ---- the same through SaltyNX, when it is there ---- */
void o2n_saltynx_find(void);
void o2n_saltynx_present(void);
void o2n_saltynx_bind(int has_color, uint32_t depth_w, uint32_t depth_h);
void o2n_saltynx_viewport(float x, float y, float w, float h);
void o2n_saltynx_scissor(int32_t x, int32_t y, int32_t w, int32_t h);
