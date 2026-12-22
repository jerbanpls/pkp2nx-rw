/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define O2N_VD_BUFS 32
#define O2N_VD_FIFO 8
#define O2N_VD_READY 4
#define O2N_VD_HOLD 12
#define O2N_VD_PICS 4
#define O2N_VD_NO_PIC 0xffffffffu

#define O2N_VD_RC(desc) (((uint32_t)(desc) << 9) | 111u)
#define O2N_VD_RC_BAD_ARG O2N_VD_RC(2004)
#define O2N_VD_RC_BUSY O2N_VD_RC(3603)
#define O2N_VD_RC_NONE O2N_VD_RC(3604)

enum {
    O2N_VD_EV_KEEP = 0,
    O2N_VD_EV_SIGNAL = 1,
    O2N_VD_EV_CLEAR = 2
};

typedef struct {
    bool reg;
    bool filled;
    bool eos;
    uint32_t gen;
    uint32_t filled_gen;
    uint16_t w;
    uint16_t h;
    int64_t ts;
    uint32_t pic;
    uint32_t pool;
    uint32_t pidx;
} O2nVdBuf;

typedef struct {
    uint32_t pic;
    uint16_t w;
    uint16_t h;
    int64_t ts;
    bool eos;
} O2nVdHeld;

typedef struct {
    int64_t ts;
    uint64_t size;
    bool eos;
} O2nVdPacket;

typedef struct {
    O2nVdBuf buf[O2N_VD_BUFS];
    uint32_t fifo[O2N_VD_FIFO];
    uint32_t fhead;
    uint32_t fcount;
    uint32_t pend[O2N_VD_BUFS];
    uint32_t phead;
    uint32_t pcount;
    O2nVdHeld held[O2N_VD_PICS];
    uint32_t nheld;
    bool eos_pending;
    O2nVdPacket q[O2N_VD_HOLD];
    uint32_t qhead;
    uint32_t qcount;
    bool busy;
    uint32_t epoch;
    bool reopen;
    uint64_t submits;
    uint64_t pictures;
    uint32_t refused;
} O2nVdCore;

typedef struct {
    uint32_t idx[O2N_VD_BUFS];
    uint32_t n;
} O2nVdFilled;

typedef struct {
    uint32_t pic[O2N_VD_BUFS + O2N_VD_PICS + 1];
    uint32_t n;
} O2nVdDropped;

void o2n_vd_init(O2nVdCore *c);
int o2n_vd_pending(const O2nVdCore *c);
uint32_t o2n_vd_register(O2nVdCore *c, uint32_t i, uint32_t pool, uint32_t pidx,
                         bool *fifo_full, O2nVdFilled *filled,
                         O2nVdDropped *drop, int *ev);
uint32_t o2n_vd_unregister(O2nVdCore *c, uint32_t i, O2nVdDropped *drop);
int o2n_vd_reset(O2nVdCore *c, O2nVdDropped *drop);
int o2n_vd_start(const O2nVdCore *c);
uint32_t o2n_vd_submit(O2nVdCore *c, uint64_t size, int64_t ts, bool eos,
                       uint32_t *slot, int *ev);
uint32_t o2n_vd_acquire(O2nVdCore *c, uint32_t *idx, uint32_t *gen);
uint32_t o2n_vd_release(O2nVdCore *c, uint32_t i, O2nVdFilled *filled,
                        O2nVdDropped *drop, int *ev);
uint32_t o2n_vd_props(const O2nVdCore *c, uint32_t i, uint16_t *w, uint16_t *h,
                      int64_t *ts, bool *eos);
bool o2n_vd_sync_reached(const O2nVdCore *c, uint32_t i, uint32_t gen);
bool o2n_vd_take(O2nVdCore *c, uint32_t *slot, O2nVdPacket *p,
                 uint32_t *epoch, bool *reopen);
int o2n_vd_done(O2nVdCore *c, uint32_t epoch, uint32_t pic, uint16_t w,
                uint16_t h, int64_t ts, bool eos, O2nVdFilled *filled,
                O2nVdDropped *drop);
