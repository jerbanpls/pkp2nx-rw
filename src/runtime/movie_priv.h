/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/movie.h"
#include "o2n/movie_core.h"
#include "o2n/spin.h"

#define MV_MAX_DEC  4
#define MV_INCAP    (4u << 20)

#define MV_TYPE_AVC 1
#define MV_TYPE_VP8 2
#define MV_TYPE_VP9 3

#define MV_FMT_ABGR 3
#define MV_FMT_NV12 4

#define MV_MODE_CPU 1
#define MV_MODE_TEX 2

enum {
    MV_REQ_NONE = 0,
    MV_REQ_FLUSH,
    MV_REQ_CLOSE,
    MV_REQ_FREE
};

typedef struct {
    O2nSpin lk;
    uint32_t key;
    uint32_t gen;
    void *self;
    int32_t type;
    int32_t fmt;
    int32_t mode;
    int32_t prio;
    void **evc;
    void *ev[4];
    int32_t w;
    int32_t h;
    bool fmt_sent;
    O2nMvCore c;
    uint8_t *in[O2N_MV_NIN];
    uint8_t *frm[O2N_MV_NOUT];
    uint32_t frm_cap[O2N_MV_NOUT];
    bool bt709;
    bool full;
    uint32_t req;
    O2nSpin rq;
    uint8_t *rgba;
    uint32_t rgba_cap;
    uint64_t dec_n;
    uint64_t dec_ns;
    uint64_t dec_max;
    uint64_t cvt_ns;
    uint64_t tex_n;
    uint64_t rgb_ns;
    uint64_t up_ns;
    uint64_t up_max;
    uint64_t pace_t0;
    uint64_t pics;
    int64_t pace_pts0;
    uint32_t pace_n;
    uint32_t ncall[20];
    uint32_t once;
} O2nMovieDec;

typedef struct {
    O2nMovieSdk sdk;
    O2nMovieDec dec[MV_MAX_DEC];
    uint32_t work;
    bool worker_up;
} O2nMovieState;

extern O2nMovieState g_o2n_movie;

uint64_t o2n_movie_now(void);
void o2n_movie_post(O2nMovieDec *d, int32_t ev, uint64_t due);
void o2n_movie_wake_worker(void);
bool o2n_movie_worker_start(void);
