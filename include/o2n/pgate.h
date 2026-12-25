/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Frame pacing logic without the GPU: which frames to show under a frame limit, how many game steps to run, and finding repeated work. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* k: screen refreshes per shown frame */
enum {
    O2N_PGATE_FRAME_US = 16667,   /* a refresh at 60 Hz */
    O2N_PGATE_KMAX = 4,           /* the largest k */
    O2N_PGATE_KEEP_MAX = 32,      /* shaders that a profile can keep in all frames */
    O2N_STEPS_GAP_US = 8 * O2N_PGATE_FRAME_US /* longer between two frames is a break */
};
/* What the profile's code asks at frame_steps; anything else begins a frame. Profiles
   in use have these numbers in them. */
enum {
    O2N_STEPS_ASK_NOW = 1, /* how many steps has the frame in progress? */
    O2N_STEPS_ASK_ONE = 2  /* a frame begins, and it wants one step */
};
/* table of repeated work */
enum {
    O2N_REPEAT_SLOTS = 1024, /* the hash has ten bits for it */
    O2N_REPEAT_PROBE = 8     /* places looked at for a key */
};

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
    uint32_t spare;                  /* groups in a row with time to spare */
    uint32_t spare_need;
    uint32_t settle;
    uint32_t since_down;
    int64_t lag_us;                  /* how far behind the display */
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
    int32_t count;                   /* below 0: slow frames, above: fast ones */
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
/* The range of k for a frame limit; limit: the profile's own highest k, 0: none. */
uint32_t o2n_pgate_k_max(uint32_t limit);
uint32_t o2n_pgate_k_min(uint32_t fps, uint32_t limit);
/* A frame begins: is it shown? own: the game itself would show it. */
bool o2n_pgate_frame(O2nPgateFrames *f, uint32_t k, bool own);
void o2n_pgate_restart(O2nPgateFrames *f); /* the next frame is a group's first */
/* ---- the controller: returns k for the next group ---- */
void o2n_pgate_ctl_init(O2nPgateCtl *c, uint32_t fps, uint32_t limit);
/* A group of that many frames took took_us and needed need_us, 0: not known; with one
   frame less it would have needed fewer_us (the same, if left out). */
uint32_t o2n_pgate_ctl_note(O2nPgateCtl *c, uint32_t group, uint64_t took_us, uint64_t need_us);
uint32_t o2n_pgate_ctl_note_fewer(O2nPgateCtl *c, uint32_t group, uint64_t took_us,
                                  uint64_t need_us, uint64_t fewer_us);
/* ---- game steps ---- */
void o2n_steps_init(O2nSteps *s, uint32_t fps, uint32_t limit);
uint32_t o2n_steps_next(O2nSteps *s, uint64_t us); /* us: since the last frame, 0: a first one */
/* scene_gpu_time: below 0 lower, above 0 raise */
int o2n_sgt_step(O2nSgtCount *c, uint64_t ns, uint64_t over, uint64_t under,
                 uint32_t over_n, uint32_t under_n);
/* ---- repeated work ---- */
uint64_t o2n_repeat_hash(const void *p, size_t n, uint64_t seed);
/* Generation gen has the piece of work. True: to note that, a key of gen or of the one
   before had to go. */
bool o2n_repeat_seen(O2nRepeat *r, uint64_t key, uint32_t gen);
/* What the table knows of a piece of work as of generation gen. */
typedef struct {
    uint32_t streak; /* seen in that many generations up to gen; 0: not in gen */
    uint32_t age;    /* generations since it was seen; UINT32_MAX: not known */
} O2nRepeatLook;
O2nRepeatLook o2n_repeat_look(const O2nRepeat *r, uint64_t key, uint32_t gen);
