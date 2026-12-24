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

/* kind waits; returns the bit of one of its slots, for the kind's own mask */
static inline uint32_t o2n_held_mark(O2nHeld *h, uint32_t kind, uint32_t slot) {
    h->held |= kind;
    return 1u << slot;
}

/* one function per kind of state */
static inline void o2n_held_vbuf(O2nHeld *h, uint32_t slot, uint64_t addr, uint32_t size) {
    if (slot < O2N_HELD_VBUFS) {
        h->vbuf = (uint16_t)(h->vbuf | o2n_held_mark(h, O2N_HELD_VBUF, slot));
        h->vbuf_size[slot] = size;
        h->vbuf_addr[slot] = addr;
    }
}

static inline void o2n_held_vattrib(O2nHeld *h, const uint32_t *words, uint32_t n) {
    const uint8_t count = (uint8_t)(n < O2N_HELD_ATTRIBS ? n : O2N_HELD_ATTRIBS);
    o2n_held_mark(h, O2N_HELD_VATTRIB, 0u); /* all of them together: no mask */
    h->nattrib = count;
    if (count)
        memcpy(h->attrib, words, count * sizeof(h->attrib[0]));
}

static inline void o2n_held_blend(O2nHeld *h, uint32_t target, uint32_t word) {
    const uint32_t t = target % O2N_HELD_TARGETS;
    h->blend = (uint8_t)(h->blend | o2n_held_mark(h, O2N_HELD_BLEND, t));
    h->blend_word[t] = word;
}

static inline void o2n_held_chmask(O2nHeld *h, uint32_t masks) {
    o2n_held_mark(h, O2N_HELD_CHMASK, 0u);
    h->chmask = masks;
}

/* faces: 1 front, 2 back; their values are elsewhere */
static inline void o2n_held_stencil(O2nHeld *h, uint32_t faces) {
    for (uint32_t f = 0; f < 2u; f++) {
        if (faces >> f & 1u)
            h->stencil = (uint8_t)(h->stencil | o2n_held_mark(h, O2N_HELD_STENCIL, f));
    }
}

static inline void o2n_held_depth_bias(O2nHeld *h, const uint32_t words[3]) {
    o2n_held_mark(h, O2N_HELD_DEPTH_BIAS, 0u);
    memcpy(h->depth_bias, words, sizeof(h->depth_bias));
}

/* false: not all of them exist, and none is taken */
static inline bool o2n_held_scissors(O2nHeld *h, uint32_t first,
                                     const uint32_t (*rect)[4], uint32_t n) {
    if (first >= O2N_HELD_SCISSORS || n > O2N_HELD_SCISSORS - first)
        return false;
    if (n) {
        const uint32_t lowest = o2n_held_mark(h, O2N_HELD_SCISSOR, first);
        h->scissor = (uint16_t)(h->scissor | ((1u << n) - 1u) * lowest);
        memcpy(h->scissor_rect[first], rect, n * sizeof(*rect));
    }
    return true;
}
