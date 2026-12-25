/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* libvpx for the workers of the two movie players; all of it is in movie_vpx.c. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <switch.h>

#include "vpx/vpx_decoder.h"
#include "vpx_player.h"

#define O2N_VPX_THREADS 3 /* of libvpx for a decoder: one for each core of the game */

/* The most frames that VP9 can have in memory of ours. libvpx itself needs up
   to 16 (8 references, 8 in work); the rest is for a stream whose size changes. */
#define O2N_VPX_BLOCKS 24

/* What the worker keeps for a decoder. All zero: libvpx is not open. */
typedef struct {
    vpx_codec_ctx_t vpx;
    bool open;
    const char *who; /* starts its log lines, with its number */
    uint32_t number;
    bool vp9;
    /* VP9 decodes into these. They stay from one stream to the next. */
    struct O2nVpxBlock {
        uint8_t *mem;
        size_t size;
        bool lent; /* libvpx has it */
    } block[O2N_VPX_BLOCKS];
    size_t bytes; /* of all blocks */
    O2nSpin lk;   /* for the blocks: libvpx's threads give them back */
} O2nVpxCodec;

typedef struct {
    const char *who;
    uint32_t number;
    bool vp9; /* else VP8 */
    int w, h;
} O2nVpxStream;

bool o2n_vpx_open(O2nVpxCodec *c, const O2nVpxStream *s);
void o2n_vpx_close(O2nVpxCodec *c); /* the blocks stay, */
void o2n_vpx_free_blocks(O2nVpxCodec *c); /* until this */
uint32_t o2n_vpx_blocks(const O2nVpxCodec *c); /* how many have memory */

/* Decodes a packet. *last: the last picture that came of it, NULL if none. False:
   it cannot be decoded; told: see vpx_first. */
bool o2n_vpx_decode(O2nVpxCodec *c, const uint8_t *packet, size_t size, uint32_t *told,
                    const vpx_image_t **last);
/* The colours of a picture shown h rows high. */
O2nYuvColours o2n_vpx_colours(const vpx_image_t *im, int h);
/* A 4:2:0 picture as NV12 of w x h: cropped, or black at the right and below. */
void o2n_vpx_to_nv12(const vpx_image_t *im, uint8_t *to, int w, int h);

/* A block of the GPU's arena, or of newlib's heap when that has no room; and
   back to where it came from, NULL too. */
void *o2n_vpx_block(size_t n);
void o2n_vpx_free(void *p);

/* The thread that decodes for one of the players. */
typedef struct {
    const char *who;  /* starts its log lines */
    const char *kind; /* of movies, for the log: "" or a word and a space */
    bool (*round)(void); /* one turn for each decoder; false: there was nothing to do */
    VpxWorker *worker;
    Thread thread;    /* libnx's record of it: stays where it is */
} O2nVpxThread;

/* At boot. False, and a line in the log: there is no thread. */
bool o2n_vpx_thread_start(O2nVpxThread *t);
