/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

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

/* libvpx's callbacks; priv is the set. */
int o2n_vpx_release_fb(void *priv, vpx_codec_frame_buffer_t *fb);
int o2n_vpx_get_fb(void *priv, size_t min, vpx_codec_frame_buffer_t *fb);

uint32_t o2n_vpx_fb_count(const O2nVpxFbSet *s);
void o2n_vpx_fb_free_all(O2nVpxFbSet *s);
void o2n_vpx_fb_unuse(O2nVpxFbSet *s); /* libvpx's decoder is gone */
uint32_t o2n_vpx_fb_count(const O2nVpxFbSet *s);
