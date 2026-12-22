/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define O2N_MV_NIN 4
#define O2N_MV_NOUT 16
#define O2N_MV_NO_IMPL 0x1000
#define O2N_MV_BAD_ARG 0x100b
#define O2N_MV_NO_OUTPUT 0x100e
#define O2N_MV_NO_INPUT 0x1011
#define O2N_MV_FLAG_EOS 4u
#define O2N_MV_STALE_NS 250000000ull
#define O2N_MV_SENT_QUEUED 1u
#define O2N_MV_SENT_FIRST 2u
#define O2N_MV_DEFER_MAX 64

enum {
    O2N_MV_EV_INPUT = 0,
    O2N_MV_EV_OUTPUT,
    O2N_MV_EV_FORMAT,
    O2N_MV_EV_ERROR
};

typedef struct {
    int32_t in;
    int32_t off;
    int32_t size;
    uint32_t flags;
    int64_t pts;
} O2nMvPacket;

typedef struct {
    uint8_t used;
    uint8_t pic;
    uint8_t cli;
    uint8_t rnd;
    uint32_t flags;
    int64_t pts;
} O2nMvOut;

typedef struct {
    uint32_t in_cap;
    int32_t nout;
    bool started;
    bool in_eos;
    bool tex_rel;
    bool out_signaled;
    int32_t infree[O2N_MV_NIN];
    int32_t ninfree;
    bool inown[O2N_MV_NIN];
    uint64_t instale[O2N_MV_NIN];
    O2nMvOut out[O2N_MV_NOUT];
    int32_t outq[O2N_MV_NOUT];
    int32_t noutq;
    O2nMvPacket pend[O2N_MV_NIN];
    int32_t npend;
    int32_t held;
    int32_t held_max;
} O2nMvCore;

typedef struct {
    struct {
        uint32_t dec;
        int32_t ev;
        uint64_t due;
    } q[O2N_MV_DEFER_MAX];
    int32_t n;
} O2nMvDefer;

void o2n_mv_init(O2nMvCore *c, uint32_t in_cap, int nout);
void o2n_mv_start(O2nMvCore *c);
uint32_t o2n_mv_acquire_input(O2nMvCore *c, uint64_t now, int32_t *idx,
                              int32_t *left, uint64_t *wake);
uint32_t o2n_mv_send(O2nMvCore *c, int32_t i, int32_t off, int32_t size,
                     int64_t pts, uint32_t flags, uint32_t *what);
bool o2n_mv_take(O2nMvCore *c, O2nMvPacket *pk, int32_t *slot);
uint32_t o2n_mv_done(O2nMvCore *c, const O2nMvPacket *pk, int32_t slot, bool got);
uint32_t o2n_mv_acquire_output(O2nMvCore *c, int32_t *idx, int64_t *pts,
                               uint32_t *flags, int32_t *left, bool *next);
int o2n_mv_rendered(O2nMvCore *c, int32_t i);
bool o2n_mv_release(O2nMvCore *c, int32_t i);
void o2n_mv_reset(O2nMvCore *c, uint64_t now, bool close);
bool o2n_mv_pending(const O2nMvCore *c);
bool o2n_mv_defer_add(O2nMvDefer *d, uint32_t dec, int32_t ev, uint64_t due);
void o2n_mv_defer_drop(O2nMvDefer *d, uint32_t dec);
bool o2n_mv_defer_next(O2nMvDefer *d, uint64_t now, uint32_t *dec,
                       int32_t *ev, uint64_t *next);
