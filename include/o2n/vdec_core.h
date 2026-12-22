/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The bookkeeping of the video decoder, without any decoding or system calls,
   so that it can be tested on its own. The game registers output buffers and
   submits packets; the decoder takes packets and hands back pictures, which are
   matched with free buffers. Calls report what the caller has to do: buffers
   now filled, pictures to drop, and what to do with the ready event. */

#pragma once

#include <stdbool.h>
#include <stdint.h>

/* ---- capacities ---- */

#define O2N_VD_BUFS  32 /* output buffers */
#define O2N_VD_FIFO  8  /* buffers waiting for a picture */
#define O2N_VD_PICS  4  /* pictures waiting for a buffer */
#define O2N_VD_HOLD  12 /* packets waiting for the decoder */
#define O2N_VD_READY 4
#define O2N_VD_NO_PIC 0xffffffffu /* a buffer without a picture */

/* ---- results, as the service numbers them ---- */

#define O2N_VD_RC(desc) (((uint32_t)(desc) << 9) | 111u) /* module 111 */
#define O2N_VD_RC_BAD_ARG O2N_VD_RC(2004)
#define O2N_VD_RC_BUSY    O2N_VD_RC(3603) /* no room now */
#define O2N_VD_RC_NONE    O2N_VD_RC(3604) /* nothing to give */

/* what to do with the event */
enum {
    O2N_VD_EV_KEEP,   /* leave it */
    O2N_VD_EV_SIGNAL, /* something is ready */
    O2N_VD_EV_CLEAR   /* nothing is */
};

/* ---- state ---- */

/* one output buffer of the game */
typedef struct {
    bool reg;            /* registered */
    bool filled;         /* holds a picture */
    bool eos;            /* or the end of the stream */
    uint32_t gen;        /* counts registrations */
    uint32_t filled_gen; /* gen of the last fill */
    uint16_t w;          /* picture size */
    uint16_t h;
    int64_t ts;          /* its time stamp */
    uint32_t pic;        /* the decoder's picture */
    uint32_t pool;       /* where the buffer lies */
    uint32_t pidx;
} O2nVdBuf;

/* a picture that found no free buffer yet */
typedef struct {
    uint32_t pic;        /* the decoder's */
    uint16_t w;
    uint16_t h;
    int64_t ts;
    bool eos;
} O2nVdHeld;

/* a submitted packet */
typedef struct {
    int64_t ts;          /* time stamp */
    uint64_t size;       /* bytes */
    bool eos;            /* last one */
} O2nVdPacket;

typedef struct {
    O2nVdBuf buf[O2N_VD_BUFS];
    uint32_t fifo[O2N_VD_FIFO];  /* free buffers, a ring */
    uint32_t fhead;
    uint32_t fcount;
    uint32_t pend[O2N_VD_BUFS];  /* filled buffers to fetch, a ring */
    uint32_t phead;
    uint32_t pcount;
    O2nVdHeld held[O2N_VD_PICS]; /* pictures waiting */
    uint32_t nheld;
    bool eos_pending;            /* the end has to be delivered */
    O2nVdPacket q[O2N_VD_HOLD];  /* packets, a ring */
    uint32_t qhead;
    uint32_t qcount;
    bool busy;                   /* the decoder has one */
    uint32_t epoch;              /* grows with each reset */
    bool reopen;                 /* decoder must start anew */
    uint64_t submits;            /* totals */
    uint64_t pictures;
    uint32_t refused;
} O2nVdCore;

/* buffers that were just filled */
typedef struct {
    uint32_t idx[O2N_VD_BUFS];
    uint32_t n;
} O2nVdFilled;

/* pictures the decoder can have back */
typedef struct {
    uint32_t pic[O2N_VD_BUFS + O2N_VD_PICS + 1];
    uint32_t n;
} O2nVdDropped;

/* ---- the game's calls ---- */

void o2n_vd_init(O2nVdCore *c);
/* give or take away output buffer i */
uint32_t o2n_vd_register(O2nVdCore *c, uint32_t i, uint32_t pool, uint32_t pidx,
                         bool *fifo_full, O2nVdFilled *filled,
                         O2nVdDropped *drop, int *ev);
uint32_t o2n_vd_unregister(O2nVdCore *c, uint32_t i, O2nVdDropped *drop);
/* a packet in; *slot: where its data goes */
uint32_t o2n_vd_submit(O2nVdCore *c, uint64_t size, int64_t ts, bool eos,
                       uint32_t *slot, int *ev);
/* take the next filled buffer, and give it back */
uint32_t o2n_vd_acquire(O2nVdCore *c, uint32_t *idx, uint32_t *gen);
uint32_t o2n_vd_release(O2nVdCore *c, uint32_t i, O2nVdFilled *filled,
                        O2nVdDropped *drop, int *ev);
/* what buffer i holds */
uint32_t o2n_vd_props(const O2nVdCore *c, uint32_t i, uint16_t *w, uint16_t *h,
                      int64_t *ts, bool *eos);
bool o2n_vd_sync_reached(const O2nVdCore *c, uint32_t i, uint32_t gen);
int o2n_vd_start(const O2nVdCore *c);
int o2n_vd_reset(O2nVdCore *c, O2nVdDropped *drop); /* forget all queued */
int o2n_vd_pending(const O2nVdCore *c);

/* ---- the decoder's side ---- */

/* the next packet to decode, if any */
bool o2n_vd_take(O2nVdCore *c, uint32_t *slot, O2nVdPacket *p,
                 uint32_t *epoch, bool *reopen);
/* its picture; stale after a reset, by epoch */
int o2n_vd_done(O2nVdCore *c, uint32_t epoch, uint32_t pic, uint16_t w,
                uint16_t h, int64_t ts, bool eos, O2nVdFilled *filled,
                O2nVdDropped *drop);
