/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The bookkeeping of the video decoder, without any decoding or system calls,
   so that it can be tested on its own. The game registers output buffers and
   submits packets; the decoder takes packets and hands back pictures, which are
   matched with free buffers. What the caller has to do after a step is in its
   O2nVdOutcome. */

#pragma once

#include <stdbool.h>
#include <stdint.h>

/* ---- capacities ---- */

#define O2N_VD_BUFS  32 /* output buffers a decoder can have registered */
#define O2N_VD_FIFO  8  /* of them, how many can be acquirable at once: the SDK's limit */
#define O2N_VD_PICS  4  /* pictures kept until a buffer is empty */
#define O2N_VD_HOLD  12 /* packets and pictures under way; one more is refused */
#define O2N_VD_READY 4  /* below this many the game is told to submit */
#define O2N_VD_NO_PIC 0xffffu /* a buffer without a picture */

/* ---- results, as the service numbers them ---- */

enum {
    O2N_VD_RC_BAD_ARG = 0xfa86f, /* 2111-2004; the game's player gives up */
    O2N_VD_RC_BUSY = 0x1c266f,   /* 2111-3603: the queue is full, submit again later */
    O2N_VD_RC_NONE = 0x1c286f    /* 2111-3604: no output yet, ask again later */
};

/* what to do with the "submission ready" event */
enum {
    O2N_VD_EV_KEEP,   /* leave it */
    O2N_VD_EV_SIGNAL, /* something is ready */
    O2N_VD_EV_CLEAR   /* nothing is */
};

/* ---- state ---- */

typedef struct {
    uint16_t pic; /* the decoder's number for it; O2N_VD_NO_PIC: only the end */
    uint16_t w, h;
    bool eos;     /* the last one */
    int64_t ts;   /* time stamp */
} O2nVdPicture;

/* one output buffer of the game */
typedef struct {
    bool reg;            /* registered */
    uint32_t gen;        /* one more each time it is emptied; never 0 then */
    uint32_t pool, pidx; /* the image it stands for */
    O2nVdPicture show;   /* neither a picture nor the end: it is empty */
} O2nVdBuf;

/* a submitted packet */
typedef struct {
    uint64_t size; /* bytes */
    int64_t ts;
    bool eos;
} O2nVdPacket;

/* which part of an array is in use, as a ring */
typedef struct {
    uint32_t head, count;
} O2nVdRing;

typedef struct {
    O2nVdBuf buf[O2N_VD_BUFS];
    uint8_t offered[O2N_VD_FIFO]; /* buffers the game can acquire */
    uint8_t empty[O2N_VD_BUFS];   /* buffers that wait for a picture */
    O2nVdRing offers, empties;
    O2nVdPacket packet[O2N_VD_HOLD];
    O2nVdRing packets;            /* that wait for the decoder */
    O2nVdPicture held[O2N_VD_PICS];
    uint32_t nheld;               /* pictures that wait for a buffer, */
    bool end_waits;               /* and behind them the end of the stream */
    bool busy;                    /* the decoder has a packet */
    uint32_t epoch;               /* grows with each reset, */
    uint32_t decoding;            /* and the one that the decoder is in */
    uint64_t submits;             /* totals */
    uint64_t pictures;
    uint32_t refused;             /* packets, for the queue was full */
} O2nVdCore;

/* What a step led to. Each step that has one starts it anew. */
typedef struct {
    uint8_t nfilled, ndropped;
    uint8_t filled[O2N_VD_BUFS];  /* buffers that were filled, in order */
    uint16_t dropped[O2N_VD_BUFS + O2N_VD_PICS]; /* pictures the decoder has back */
    bool not_offered;             /* the buffer waits for a picture, but cannot be acquired */
    int ev;                       /* for the ready event */
} O2nVdOutcome;

void o2n_vd_init(O2nVdCore *c);
uint32_t o2n_vd_pending(const O2nVdCore *c); /* packets and pictures under way */
bool o2n_vd_wants_more(const O2nVdCore *c);  /* the game should submit */

/* ---- output buffers. False: there is no such buffer, and nothing changed. ---- */

bool o2n_vd_register(O2nVdCore *c, uint32_t i, uint32_t pool, uint32_t pidx, O2nVdOutcome *out);
bool o2n_vd_release(O2nVdCore *c, uint32_t i, O2nVdOutcome *out);
bool o2n_vd_unregister(O2nVdCore *c, uint32_t i, O2nVdOutcome *out);

/* A buffer as the game got it, before its picture was there. */
typedef struct {
    uint32_t buf, gen;
} O2nVdTicket;
bool o2n_vd_acquire(O2nVdCore *c, O2nVdTicket *t);
/* Whether its picture came; also true for a buffer that cannot be. */
bool o2n_vd_reached(const O2nVdCore *c, O2nVdTicket t);
/* How many buffers the game acquired whose pictures have not come. */
uint32_t o2n_vd_awaited(const O2nVdCore *c);
/* What is in buffer i; NULL: nothing yet, or there is no such buffer. */
const O2nVdPicture *o2n_vd_picture(const O2nVdCore *c, uint32_t i);

/* ---- packets ---- */

/* The place, of O2N_VD_HOLD, that the next packet gets; -1: it will be refused. */
int32_t o2n_vd_next_place(const O2nVdCore *c);
bool o2n_vd_submit(O2nVdCore *c, O2nVdPacket p);

typedef struct {
    O2nVdPacket packet;
    uint32_t place; /* not used again before the job is done */
    uint32_t epoch;
    bool reopen;    /* a reset came since the last job: the decoder is to start anew */
} O2nVdJob;
bool o2n_vd_take(O2nVdCore *c, O2nVdJob *job);
/* pic: what was decoded, or O2N_VD_NO_PIC. */
void o2n_vd_done(O2nVdCore *c, const O2nVdJob *job, uint16_t pic, uint16_t w, uint16_t h,
                 O2nVdOutcome *out);

/* ---- starting over ---- */

/* Forgets what waits; the buffers stay, with what is in them. */
void o2n_vd_reset(O2nVdCore *c, O2nVdOutcome *out);
/* Gives up all pictures, and is as after o2n_vd_init. */
void o2n_vd_close(O2nVdCore *c, O2nVdOutcome *out);
