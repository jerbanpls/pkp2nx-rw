/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <switch.h>

#include "vpx/vpx_decoder.h"

/* Threads of one decoder, and the most frame buffers it can hold. */
#define O2N_VPX_FB_MAX  24
#define O2N_VPX_THREADS 3

/* Memory libvpx decodes frames into, kept from one to the next. */
typedef struct {
    uint8_t *p; /* NULL: none */
    size_t size;
    bool used;  /* libvpx has it */
} O2nVpxFb;

typedef struct {
    O2nVpxFb fb[O2N_VPX_FB_MAX];
    size_t bytes;    /* in all of them */
    const char *who; /* for the log, with the decoder's number */
    uint32_t k;
} O2nVpxFbSet;

/* A decoder of VP9, or else VP8, for pictures of w x h, which takes its frame
   buffers from the set; who and k of the set are filled in already. */
bool o2n_vpx_open(vpx_codec_ctx_t *vpx, O2nVpxFbSet *set, bool vp9, int w, int h);

/* libvpx's callbacks; priv is the set. */
int o2n_vpx_release_fb(void *priv, vpx_codec_frame_buffer_t *fb);
int o2n_vpx_get_fb(void *priv, size_t min, vpx_codec_frame_buffer_t *fb);

uint32_t o2n_vpx_fb_count(const O2nVpxFbSet *s);
void o2n_vpx_fb_free_all(O2nVpxFbSet *s);
void o2n_vpx_fb_unuse(O2nVpxFbSet *s); /* libvpx's decoder is gone */

/* A block of the GPU's arena, or of newlib's heap when that has no room; and
   back to where it came from, NULL too. */
void *o2n_vpx_block(size_t n);
void o2n_vpx_free(void *p);

/* The thread that decodes for one of the players. */
typedef struct {
    const char *who;  /* starts its log lines */
    const char *kind; /* of movies, for the log: "" or a word and a space */
    ThreadFunc run;
    void *arg;
    bool *up;         /* set (release) once it runs */
    Thread thread;    /* libnx's record of it: stays where it is */
} O2nVpxWorker;

/* At boot. False, and a line in the log: there is no thread. */
bool o2n_vpx_worker_start(O2nVpxWorker *w);
