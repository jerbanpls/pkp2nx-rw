/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The upscaling passes: their names, the numbers their shaders are given, and the pictures that test them on the GPU. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

enum {
    O2N_UP_NONE,  /* bilinear */
    O2N_UP_SHARP, /* bilinear, then sharpened */
    O2N_UP_FSR1,
    O2N_UP_COUNT = 3
};

/* strength of the sharpening step of each mode */
extern const float o2n_up_strength[O2N_UP_COUNT];

/* The test pictures, sizes and places in texels. */
enum {
    /* a cut-out scaled up: its picture, the part taken, what it goes to */
    O2N_UP_TEST_SRC = 12, O2N_UP_TEST_CROP_AT = 2, O2N_UP_TEST_CROP = 8,
    O2N_UP_TEST_DST = 16, O2N_UP_TEST_RECT = 12,
    O2N_UP_TEST_TOL = 8,      /* how far a value may be off */
    /* FXAA: the picture's side, and how many texels it must change at least */
    O2N_UP_FXAA_N = 16, O2N_UP_FXAA_BLEND = 8,
    /* a slanted edge; how far a value may be off, and how many may */
    O2N_UP_EDGE_SRC = 20, O2N_UP_EDGE_CROP_AT = 2, O2N_UP_EDGE_CROP = 16,
    O2N_UP_EDGE_DST = 32, O2N_UP_EDGE_TOL = 16, O2N_UP_EDGE_ALLOW = 48,
};
/* What a target is filled with before a pass, to see which texels it drew. No
   pass can make either: its alpha is not 1, and as a half it is -5. */
#define O2N_UP_TEST_MARKER 0x3C5A69C3u
#define O2N_UP_HDR_MARKER 0xC500u

/* a rectangle in texels */
typedef struct {
    uint32_t x;
    uint32_t y;
    uint32_t w;
    uint32_t h;
} O2nUpRect;

/* the uniform block of the shaders */
typedef struct {
    float frag[4];                   /* window position to source */
    float map[4];                    /* scale and offset */
    float lim[4];                    /* clamp of the samples */
    float misc[4];                   /* strength and sizes */
    int32_t box[4];                  /* the source part's first texel and last */
} O2nUpUniforms;
_Static_assert(sizeof(O2nUpUniforms) == 80, "five vec4 in the shaders' std140 block");

/* ---- names of the modes ---- */
/* A number that is no mode counts as O2N_UP_NONE. */
const char *o2n_up_name(uint32_t mode);          /* in profiles, "" for none */
const char *o2n_up_label(uint32_t mode);         /* for people */
const char *o2n_up_passes(uint32_t mode, bool fxaa); /* the same, with FXAA if that runs first */
uint32_t o2n_up_from_name(const char *name);     /* NULL and unknown ones: none */
/* ---- geometry ---- */
/* The uniforms that draw src, a part of a tex_w x tex_h texture, onto dst of a
   target target_h high. flip: gl_FragCoord counts rows from the last one. */
void o2n_up_uniforms(O2nUpUniforms *u, O2nUpRect src, uint32_t tex_w, uint32_t tex_h,
                     O2nUpRect dst, uint32_t target_h, bool flip, float strength);
/* The rectangle in window coordinates, for a window whose rows may be flipped. */
O2nUpRect o2n_up_window_rect(O2nUpRect r, uint32_t target_h, bool flip);
/* ---- test pictures: make one, check the result ---- */
typedef struct {
    uint32_t wrong;   /* texels that are not as they should be */
    uint32_t first;   /* the first of those */
    uint32_t blended; /* FXAA: right ones it has changed */
} O2nUpCheck;
void o2n_up_test_source(uint32_t *texels);
O2nUpCheck o2n_up_test_check(const uint32_t *texels);
/* binary16, rounded to nearest */
uint16_t o2n_up_half(float value);
float o2n_up_float(uint16_t half);
/* in high range */
void o2n_up_hdr_source(uint16_t *texels);
O2nUpCheck o2n_up_hdr_check(const uint16_t *texels);
/* anti-aliasing */
void o2n_up_fxaa_source(uint32_t *texels);
void o2n_up_fxaa_hdr_source(uint16_t *texels);
O2nUpCheck o2n_up_fxaa_check(const uint32_t *texels);
O2nUpCheck o2n_up_fxaa_hdr_check(const uint16_t *texels);
/* The slanted edge: its picture, or what scaling it up should give. */
void o2n_up_edge_picture(uint32_t *texels, bool scaled);
typedef struct {
    uint32_t wrong; /* values further off than the tolerance */
    uint32_t worst; /* furthest off */
} O2nUpEdge;
O2nUpEdge o2n_up_edge_check(const uint32_t *texels);
