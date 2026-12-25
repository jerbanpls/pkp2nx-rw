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

/* How long to sleep before presenting at now. A frame more than an interval late
   starts the rhythm again, instead of frames that catch up. */
static inline uint64_t o2n_fps_limit_wait(O2nFpsLimit *l, uint64_t now) {
    if (l->interval == 0u)
        return 0u;
    uint64_t due = l->next;
    if (due == 0u || now >= due + l->interval)
        due = now;
    l->next = due + l->interval;
    return due > now ? due - now : 0u;
}

/* start a new window */
static inline void o2n_pace_restart(O2nPace *p) {
    p->n = 0u;
}

/* The frame came late or nearly so: half the sleep, but not again at once. */
static inline void o2n_pace_shrink(O2nPace *p) {
    if (p->d_us && !p->cool) {
        p->cool = O2N_PACE_COOL;
        p->backoffs += 1u;
        p->d_us >>= 1;
    }
    p->hold = O2N_PACE_HOLD;
    o2n_pace_restart(p);
}

/* A frame that waited for the display. At the end of a window in which even the
   shortest wait was long, half of what it had to spare is slept. */
static inline void o2n_pace_spare(O2nPace *p, uint32_t wait_us) {
    if (p->n++ == 0u || p->min_us > wait_us)
        p->min_us = wait_us;
    if (p->n < O2N_PACE_WINDOW)
        return;
    o2n_pace_restart(p);
    if (!p->hold && p->min_us > O2N_PACE_AIM_US) {
        const uint32_t half = (p->min_us - O2N_PACE_AIM_US) / 2u;
        p->d_us += half < O2N_PACE_STEP_US ? half : O2N_PACE_STEP_US;
    }
}

/* one frame: returns the sleep for the next, at most three quarters of a period */
static inline uint32_t o2n_pace_step(O2nPace *p, bool has_wait, uint64_t wait_us,
                                     bool late, uint32_t period_us) {
    p->hold -= p->hold != 0u;
    p->cool -= p->cool != 0u;
    if (late || (has_wait && wait_us < O2N_PACE_LOW_US))
        o2n_pace_shrink(p);
    else if (has_wait)
        o2n_pace_spare(p, wait_us < UINT32_MAX ? (uint32_t)wait_us : UINT32_MAX);

    const uint32_t most = period_us / 4u * 3u;
    if (p->d_us > most)
        p->d_us = most;
    return p->d_us;
}

/* ---- the block ---- */
long o2n_fps_find(const uint8_t *mem, size_t len);
void o2n_fps_frame(uint8_t *block, O2nFpsState *st, uint64_t tick, uint64_t hz);
void o2n_fps_bind(O2nFpsState *st, int has_color, uint32_t depth_w, uint32_t depth_h);
void o2n_fps_viewport(O2nFpsState *st, float x, float y, float w, float h);
void o2n_fps_scissor(O2nFpsState *st, int32_t x, int32_t y, int32_t w, int32_t h);
/* ---- the game's own figures ---- */
/* The graphics service counts, on its thread, while there is a block to show
   them in; without one nobody would see them. */
typedef struct {
    uint8_t *block; /* set once, before the game runs */
    O2nFpsState state;
} O2nFpsFeed;
extern O2nFpsFeed g_o2n_fps;

uint8_t *o2n_saltynx_find(void); /* goes through the process's memory: NULL if there is none */
