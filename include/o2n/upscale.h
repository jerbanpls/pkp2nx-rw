/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

enum {
    O2N_UP_NONE = 0,
    O2N_UP_SHARP = 1,
    O2N_UP_FSR1 = 2,
    O2N_UP_COUNT = 3
};

#define O2N_UP_SHARP_STRENGTH 1.0f
#define O2N_UP_FSR1_STRENGTH 0.87055056f

#define O2N_UP_TEST_SRC 12u
#define O2N_UP_TEST_CROP_X 2u
#define O2N_UP_TEST_CROP_Y 2u
#define O2N_UP_TEST_CROP 8u
#define O2N_UP_TEST_DST 16u
#define O2N_UP_TEST_RECT 12u
#define O2N_UP_TEST_MARKER 0x44332211u
#define O2N_UP_TEST_TOL 8u

#define O2N_UP_HDR_MARKER 0xC700u

#define O2N_UP_FXAA_N 16u
#define O2N_UP_FXAA_BLEND 8u

#define O2N_UP_EDGE_SRC 20u
#define O2N_UP_EDGE_CROP_XY 2u
#define O2N_UP_EDGE_CROP 16u
#define O2N_UP_EDGE_DST 32u
#define O2N_UP_EDGE_TOL 16u
#define O2N_UP_EDGE_ALLOW 48u

typedef struct {
    uint32_t x;
    uint32_t y;
    uint32_t w;
    uint32_t h;
} O2nUpRect;

typedef struct {
    float frag[4];
    float map[4];
    float lim[4];
    float misc[4];
    int32_t box[4];
} O2nUpUniforms;
_Static_assert(sizeof(O2nUpUniforms) == 80, "std140 block");

const char *o2n_up_name(uint32_t mode);
const char *o2n_up_label(uint32_t mode);
const char *o2n_up_passes(uint32_t mode, bool fxaa);
uint32_t o2n_up_from_name(const char *name);
void o2n_up_uniforms(O2nUpUniforms *u, O2nUpRect src, uint32_t tex_w, uint32_t tex_h,
                     O2nUpRect dst, uint32_t target_h, bool flip_frag, float strength);
O2nUpRect o2n_up_window_rect(O2nUpRect dst, uint32_t target_h, bool flip_window);
void o2n_up_test_source(uint32_t *texels);
uint32_t o2n_up_test_check(const uint32_t *texels, uint32_t *first);
uint16_t o2n_up_half(float f);
float o2n_up_float(uint16_t h);
void o2n_up_hdr_source(uint16_t *texels);
uint32_t o2n_up_hdr_check(const uint16_t *texels, uint32_t *first);
void o2n_up_fxaa_source(uint32_t *texels);
void o2n_up_fxaa_hdr_source(uint16_t *texels);
uint32_t o2n_up_fxaa_check(const uint32_t *texels, uint32_t *blended, uint32_t *first);
uint32_t o2n_up_fxaa_hdr_check(const uint16_t *texels, uint32_t *blended, uint32_t *first);
void o2n_up_edge_source(uint32_t *texels);
void o2n_up_edge_expect(uint32_t *texels);
uint32_t o2n_up_edge_check(const uint32_t *texels, uint32_t *worst);
