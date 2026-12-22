/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* State the game set on a command buffer that has not been recorded yet. Several calls in a row are collected here and sent as one. */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/* bits of O2nHeld.held: what is waiting */
#define O2N_HELD_VBUF 1u
#define O2N_HELD_VATTRIB 2u
#define O2N_HELD_BLEND 4u
#define O2N_HELD_CHMASK 8u
#define O2N_HELD_STENCIL 16u
#define O2N_HELD_DEPTH_BIAS 32u
#define O2N_HELD_SCISSOR 64u

/* how many of each there are */
#define O2N_HELD_VBUFS 16u
#define O2N_HELD_ATTRIBS 32u
#define O2N_HELD_TARGETS 8u
#define O2N_HELD_SCISSORS 16u

typedef struct {
    uint32_t held;                   /* O2N_HELD_* bits */
    uint16_t vbuf;                   /* buffers set */
    uint16_t scissor;                /* scissors set */
    uint8_t blend;                   /* targets set */
    uint8_t stencil;                 /* faces set */
    uint8_t nattrib;                 /* attributes */
    uint64_t vbuf_addr[O2N_HELD_VBUFS];
    uint32_t vbuf_size[O2N_HELD_VBUFS];
    uint32_t blend_word[O2N_HELD_TARGETS];
    uint32_t chmask;
    uint32_t depth_bias[3];
    uint32_t attrib[O2N_HELD_ATTRIBS];
    uint32_t scissor_rect[O2N_HELD_SCISSORS][4];
} O2nHeld;

/* all of it has been recorded */
static inline void o2n_held_sent(O2nHeld *h) {
    h->held = 0;
    h->vbuf = 0;
    h->scissor = 0;
    h->blend = 0;
    h->stencil = 0;
}

/* one function per kind of state */
static inline void o2n_held_vbuf(O2nHeld *h, uint32_t slot, uint64_t addr, uint32_t size) {
    if (slot >= O2N_HELD_VBUFS)
        return;
    h->vbuf_addr[slot] = addr;
    h->vbuf_size[slot] = size;
    h->vbuf |= (uint16_t)(1u << slot);
    h->held |= O2N_HELD_VBUF;
}

static inline void o2n_held_vattrib(O2nHeld *h, const uint32_t *words, uint32_t n) {
    if (n > O2N_HELD_ATTRIBS)
        n = O2N_HELD_ATTRIBS;
    if (n > 0)
        memcpy(h->attrib, words, (size_t)n * sizeof(uint32_t));
    h->nattrib = (uint8_t)n;
    h->held |= O2N_HELD_VATTRIB;
}

static inline void o2n_held_blend(O2nHeld *h, uint32_t target, uint32_t word) {
    target &= (O2N_HELD_TARGETS - 1u);
    h->blend_word[target] = word;
    h->blend |= (uint8_t)(1u << target);
    h->held |= O2N_HELD_BLEND;
}

static inline void o2n_held_chmask(O2nHeld *h, uint32_t masks) {
    h->chmask = masks;
    h->held |= O2N_HELD_CHMASK;
}

static inline void o2n_held_stencil(O2nHeld *h, uint32_t faces) {
    faces &= 3u;
    if (!faces)
        return;
    h->stencil |= (uint8_t)faces;
    h->held |= O2N_HELD_STENCIL;
}

static inline void o2n_held_depth_bias(O2nHeld *h, const uint32_t words[3]) {
    memcpy(h->depth_bias, words, 3u * sizeof(uint32_t));
    h->held |= O2N_HELD_DEPTH_BIAS;
}

static inline bool o2n_held_scissors(O2nHeld *h, uint32_t first,
                                     const uint32_t (*rect)[4], uint32_t n) {
    if (first >= O2N_HELD_SCISSORS || n > O2N_HELD_SCISSORS - first)
        return false;
    for (uint32_t i = 0; i < n; i++) {
        memcpy(h->scissor_rect[first + i], rect[i], 4u * sizeof(uint32_t));
        h->scissor |= (uint16_t)(1u << (first + i));
    }
    if (n != 0)
        h->held |= O2N_HELD_SCISSOR;
    return true;
}
