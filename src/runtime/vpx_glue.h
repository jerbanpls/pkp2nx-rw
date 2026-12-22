/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "vpx/vpx_decoder.h"

#define O2N_VPX_THREADS 3
#define O2N_VPX_FB_MAX  24

typedef struct {
    uint8_t *p;
    size_t size;
    bool used;
} O2nVpxFb;

typedef struct {
    O2nVpxFb fb[O2N_VPX_FB_MAX];
    size_t bytes;
    const char *who;
    uint32_t k;
} O2nVpxFbSet;

int o2n_vpx_get_fb(void *priv, size_t min, vpx_codec_frame_buffer_t *fb);
int o2n_vpx_release_fb(void *priv, vpx_codec_frame_buffer_t *fb);
void o2n_vpx_fb_unuse(O2nVpxFbSet *s);
void o2n_vpx_fb_free_all(O2nVpxFbSet *s);
uint32_t o2n_vpx_fb_count(const O2nVpxFbSet *s);
