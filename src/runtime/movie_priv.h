/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/log.h"
#include "o2n/movie.h"
#include "o2n/movie_core.h"
#include "o2n/spin.h"

#define MV_MAX_DEC  4           /* decoders at once */
#define MV_INCAP    (4u << 20)  /* bytes of one input buffer */

/* The game's numbers: codec, output format, output mode. */
#define MV_TYPE_VP9 3
#define MV_TYPE_VP8 2
#define MV_TYPE_AVC 1

#define MV_FMT_NV12 4
#define MV_FMT_ABGR 3

#define MV_MODE_TEX 2 /* into the game's texture */
#define MV_MODE_CPU 1

/* What a game thread asks of the worker (O2nMovieDec.req). */
enum {
    MV_REQ_NONE = 0,
    MV_REQ_FLUSH, /* drop what is queued */
    MV_REQ_CLOSE, /* and libvpx's decoder with it */
    MV_REQ_FREE   /* and all memory: the client is gone */
};

/* One decoder. lk: for c, the size and the slot itself; rq: one request at a
   time. In use while key is not 0. */
typedef struct {
    O2nSpin lk;
    uint32_t key, gen; /* key: slot + 1, and gen above it */
    void *self;        /* the client's object, whose [1] is this */
    int32_t type, fmt, mode, prio;
    /* the client's four events, and its list of them */
    void **evc;
    void *ev[4];
    int32_t w, h;      /* 0 until known */
    bool fmt_sent;
    /* buffers: what is where, the packets in, the pictures (NV12) out */
    O2nMvCore c;
    uint8_t *in[O2N_MV_NIN], *frm[O2N_MV_NOUT];
    uint32_t frm_cap[O2N_MV_NOUT];
    bool bt709, full; /* the stream's colours */
    uint32_t req;     /* MV_REQ_*, 0 again when done */
    O2nSpin rq;
    uint8_t *rgba;    /* a picture on its way to a texture */
    uint32_t rgba_cap;
    /* for the log: packets and pictures, and the time each step took */
    uint64_t dec_n, dec_ns, dec_max, cvt_ns;
    uint64_t tex_n, rgb_ns, up_ns, up_max;
    uint64_t pace_t0, pics; /* and how fast pictures are taken */
    int64_t pace_pts0;
    uint32_t pace_n;
    uint32_t ncall[20]; /* by C_* */
    uint32_t once;
} O2nMovieDec;

/* The decoders, the SDK's functions, and the worker thread: work changes when
   there is some, and is what it sleeps on. */
typedef struct {
    O2nMovieSdk sdk; /* its functions */
    O2nMovieDec dec[MV_MAX_DEC]; /* by slot */
    uint32_t work;  /* one more for each thing to do */
    bool worker_up; /* at boot; without it no movie plays */
} O2nMovieState;

extern O2nMovieState g_o2n_movie; /* movie.c */

/* The worker is told that there is something to do. */
void o2n_movie_wake_worker(void);
/* Event ev of d is raised at due, a time of o2n_movie_now (ns). */
void o2n_movie_post(O2nMovieDec *d, int32_t ev, uint64_t due);
uint64_t o2n_movie_now(void);
/* Makes *at at least `need` bytes of the GPU's memory; what was there is lost.
   False: there is none, and *at is NULL. */
bool o2n_movie_room(uint8_t **at, uint32_t *cap, size_t need);

/* --- for the log ----------------------------------------------------------- */

static inline uint32_t mv_index(const O2nMovieDec *d) {
    return (uint32_t)(d - g_o2n_movie.dec);
}

#define MV_LOG(level, d, text, ...) \
    o2n_log(level, "movie: decoder %u: " text, mv_index(d), ##__VA_ARGS__)
#define MV_INFO(...) MV_LOG(O2N_LOG_INFO, __VA_ARGS__)
#define MV_ERR(...)  MV_LOG(O2N_LOG_ERROR, __VA_ARGS__)

/* What a decoder says once: bits of O2nMovieDec.once. */
enum {
    MV_TOLD_REFUSED,
    MV_TOLD_NO_TEXTURE,
    MV_TOLD_FORMAT,
    MV_TOLD_NO_RGBA,
    MV_TOLD_WRITE,
    MV_TOLD_SYNC,
    MV_TOLD_SMALL,
    MV_TOLD_QUEUE_FULL,
    MV_TOLD_DECODE,
    MV_TOLD_LAYOUT,
    MV_TOLD_SIZE,
    MV_TOLD_NO_FRAME,
    MV_TOLD_NO_EVENT /* one for each event: the last */
};

static inline bool mv_first(O2nMovieDec *d, unsigned what) {
    const uint32_t bit = 1u << what;
    return (__atomic_fetch_or(&d->once, bit, __ATOMIC_RELAXED) & bit) == 0u;
}

/* A mean time in ms, with two decimals. */
#define MV_MS "%lu.%02lu"
typedef struct {
    unsigned long ms, part;
} MvMs;

static inline MvMs mv_mean(uint64_t ns, uint64_t count) {
    const uint64_t mean = count ? ns / count : ns;
    return (MvMs){(unsigned long)(mean / 1000000u), (unsigned long)(mean / 10000u % 100u)};
}

/* --- the size of the pictures ---------------------------------------------- */

typedef struct {
    int w, h;
} MvSize;

/* Until it is known: 1920 x 1080. */
static inline MvSize mv_size(const O2nMovieDec *d) {
    return (MvSize){d->w > 0 ? d->w : 1920, d->h > 0 ? d->h : 1080};
}
