/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* What a movie decoder of the game has where, without decoding, locks or clock:
   its input buffers with the packets, its output buffers with the pictures, and
   the events that are to be raised later. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define O2N_MV_NIN  4 /* input buffers of a decoder */
#define O2N_MV_NOUT 16 /* output buffers, at most */

/* results the game gets */
enum {
    O2N_MV_NO_IMPL = 0x1000,
    O2N_MV_BAD_ARG = 0x100b,
    O2N_MV_NO_OUTPUT = 0x100e,
    O2N_MV_NO_INPUT = 0x1011
};

#define O2N_MV_FLAG_EOS 4u /* of a packet or picture: the last one */

/* events to the game */
enum {
    O2N_MV_EV_INPUT = 0,
    O2N_MV_EV_OUTPUT,
    O2N_MV_EV_FORMAT,
    O2N_MV_EV_ERROR
};

/* a packet of compressed video, in input buffer `in` */
typedef struct {
    int32_t in, off, size; /* size bytes, from off on */
    uint32_t flags;        /* O2N_MV_FLAG_EOS, and others that only pass through */
    int64_t pts; /* time stamp */
} O2nMvPacket;

/* Where a buffer is. Of the free and of the queued ones the first to come is
   the first to go. */
typedef enum {
    O2N_MV_FREE,
    O2N_MV_CLIENT,
    O2N_MV_SHOWN,  /* an output: the client has it, and its picture is in a texture */
    O2N_MV_QUEUED, /* an input waits for the worker, an output for the client */
    O2N_MV_WORKER,
    O2N_MV_SPENT   /* an input given back after the end: out of use until a reset */
} O2nMvWhere;

typedef struct {
    O2nMvWhere where;
    bool pic;           /* an output: there is a picture in its memory */
    uint64_t turn;      /* the lower came first */
    uint64_t taken_at;  /* a free input: when a reset took it from the client; 0: none did */
    O2nMvPacket packet; /* an input's, or the one an output's picture came from */
} O2nMvBuffer;

typedef struct {
    O2nMvBuffer in[O2N_MV_NIN], out[O2N_MV_NOUT];
    uint64_t turns;
    uint32_t in_cap;  /* bytes of an input */
    int32_t nout;     /* outputs in use */
    int32_t held_max; /* the most outputs the client had at once */
    bool started;
    bool ended;       /* the last packet was sent */
    bool releases;    /* this client gives back what it has shown */
    bool kick;        /* the worker may have something to do now; whoever sees it clears it */
} O2nMvCore;

/* A new decoder; nout: 1 to O2N_MV_NOUT, anything else is taken as the most. */
void o2n_mv_init(O2nMvCore *c, uint32_t in_cap, int32_t nout);
void o2n_mv_run(O2nMvCore *c, bool on); /* off, as at first: no buffer is handed out */
/* All buffers are free again. Flush: the client may still read a picture it had;
   close: the pictures are gone as well. */
void o2n_mv_flush(O2nMvCore *c, uint64_t now);
void o2n_mv_close(O2nMvCore *c, uint64_t now);

/* ---- packets ---- */

typedef struct {
    int32_t idx;    /* -1: none can be had, */
    int32_t left;   /* how many more are free */
    uint64_t again; /* but one at this time, when an input that a reset took has
                       rested: the client may still write to it. 0: at an event */
} O2nMvInput;
O2nMvInput o2n_mv_get_input(O2nMvCore *c, uint64_t now);

typedef enum { O2N_MV_REFUSED, O2N_MV_TAKEN_BACK, O2N_MV_ACCEPTED } O2nMvSent;
O2nMvSent o2n_mv_send(O2nMvCore *c, const O2nMvPacket *packet);
int32_t o2n_mv_waiting(const O2nMvCore *c); /* packets */

/* ---- the worker's side: one job at a time ---- */

typedef struct {
    O2nMvPacket packet;
    int32_t out; /* the output for its picture */
} O2nMvJob;
bool o2n_mv_take(O2nMvCore *c, O2nMvJob *job);

/* What the client has to be told. */
typedef struct {
    bool input, output;
} O2nMvNews;
O2nMvNews o2n_mv_done(O2nMvCore *c, const O2nMvJob *job, bool got);

/* ---- pictures ---- */

typedef struct {
    int32_t idx;  /* -1: there is none */
    int32_t left; /* how many more wait */
    uint32_t flags;
    int64_t pts;
} O2nMvPicture;
O2nMvPicture o2n_mv_get_output(O2nMvCore *c);
void o2n_mv_shown(O2nMvCore *c, int32_t i); /* its picture was put into a texture */
bool o2n_mv_release(O2nMvCore *c, int32_t i); /* false: the client did not have it */

/* ---- the pictures' size ---- */

typedef struct {
    int w, h;
} O2nMvSize;

/* All zero for a new decoder. While the size is not settled, it comes from
   Configure, or else from the movie's first key frame. */
typedef struct {
    O2nMvSize size; /* 0: not known */
    bool settled;   /* the client was told it, and makes its textures from that */
    bool old;       /* it is of the movie before, and stands only if no other comes */
    bool stopped;   /* since the last Start: a Configure now is for another movie */
} O2nMvFormat;

O2nMvSize o2n_mv_size(const O2nMvFormat *f);      /* 1920 x 1080 while it is not known */
bool o2n_mv_size_open(const O2nMvFormat *f);      /* a key frame may say it */
bool o2n_mv_size_offer(O2nMvFormat *f, O2nMvSize s); /* true: taken */
void o2n_mv_size_configure(O2nMvFormat *f, O2nMvSize s); /* s: 0 if it was not told */
void o2n_mv_size_anew(O2nMvFormat *f); /* the next movie's is told anew */
bool o2n_mv_size_settle(O2nMvFormat *f); /* true: the client has to be told now */

/* ---- events for later ---- */

typedef struct {
    uint64_t due;
    uint32_t dec; /* the decoder's key */
    int32_t ev;
} O2nMvLater;

#define O2N_MV_LATER_MAX 64
typedef struct {
    O2nMvLater list[O2N_MV_LATER_MAX];
    int32_t n;
} O2nMvLaters;

bool o2n_mv_later_add(O2nMvLaters *l, O2nMvLater e); /* false: the list is full */
void o2n_mv_later_drop(O2nMvLaters *l, uint32_t dec);
/* Takes out the first in the list that is due. False: none is, and next->due is
   the earliest time that one will be, 0 for an empty list. */
bool o2n_mv_later_next(O2nMvLaters *l, uint64_t now, O2nMvLater *next);
