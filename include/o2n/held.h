/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* State the game set on a command buffer that has not been recorded yet. Several calls in a row are collected here and sent as one. */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/* how many of each there are */
#define O2N_HELD_VBUFS    16u
#define O2N_HELD_ATTRIBS  32u
#define O2N_HELD_TARGETS  8u
#define O2N_HELD_SCISSORS 16u

/* O2nHeld.waiting: for each kind of state a field with a bit per slot; a kind
   that goes out as a whole has one bit */
#define O2N_HELD_VBUF       0x000000000000ffffull
#define O2N_HELD_SCISSOR    0x00000000ffff0000ull
#define O2N_HELD_BLEND      0x000000ff00000000ull
#define O2N_HELD_STENCIL    0x0000030000000000ull
#define O2N_HELD_VATTRIB    0x0000040000000000ull
#define O2N_HELD_CHMASK     0x0000080000000000ull
#define O2N_HELD_DEPTH_BIAS 0x0000100000000000ull

typedef struct {
    uint64_t waiting;                /* O2N_HELD_*: what is not sent yet */
    uint8_t nattrib;                 /* attributes */
    uint32_t chmask;                 /* color masks of all targets */
    uint32_t attrib[O2N_HELD_ATTRIBS];
    uint32_t blend_word[O2N_HELD_TARGETS];
    uint32_t depth_bias[3];          /* as the record has them */
    uint32_t vbuf_size[O2N_HELD_VBUFS];
    uint64_t vbuf_addr[O2N_HELD_VBUFS];
    uint32_t scissor_rect[O2N_HELD_SCISSORS][4];
} O2nHeld;

/* the waiting slots of one kind, slot 0 in bit 0 */
static inline uint32_t o2n_held_slots(const O2nHeld *h, uint64_t field) {
    return (uint32_t)((h->waiting & field) >> __builtin_ctzll(field));
}

/* slots: bit 0 for slot 0 of the kind */
static inline void o2n_held_mark(O2nHeld *h, uint64_t field, uint32_t slots) {
    h->waiting |= (uint64_t)slots << __builtin_ctzll(field);
}

/* one function per kind of state */
static inline void o2n_held_vbuf(O2nHeld *h, uint32_t slot, uint64_t addr, uint32_t size) {
    if (slot < O2N_HELD_VBUFS) {
        o2n_held_mark(h, O2N_HELD_VBUF, 1u << slot);
        h->vbuf_size[slot] = size;
        h->vbuf_addr[slot] = addr;
    }
}

static inline void o2n_held_vattrib(O2nHeld *h, const uint32_t *words, uint32_t n) {
    const uint8_t count = (uint8_t)(n < O2N_HELD_ATTRIBS ? n : O2N_HELD_ATTRIBS);
    o2n_held_mark(h, O2N_HELD_VATTRIB, 1u);
    h->nattrib = count;
    if (count)
        memcpy(h->attrib, words, count * sizeof(h->attrib[0]));
}

static inline void o2n_held_blend(O2nHeld *h, uint32_t target, uint32_t word) {
    const uint32_t t = target % O2N_HELD_TARGETS;
    o2n_held_mark(h, O2N_HELD_BLEND, 1u << t);
    h->blend_word[t] = word;
}

static inline void o2n_held_chmask(O2nHeld *h, uint32_t masks) {
    o2n_held_mark(h, O2N_HELD_CHMASK, 1u);
    h->chmask = masks;
}

/* faces: 1 front, 2 back; their values are elsewhere */
static inline void o2n_held_stencil(O2nHeld *h, uint32_t faces) {
    o2n_held_mark(h, O2N_HELD_STENCIL, faces & 3u);
}

static inline void o2n_held_depth_bias(O2nHeld *h, const uint32_t words[3]) {
    o2n_held_mark(h, O2N_HELD_DEPTH_BIAS, 1u);
    memcpy(h->depth_bias, words, sizeof(h->depth_bias));
}

/* false: not all of them exist, and none is taken */
static inline bool o2n_held_scissors(O2nHeld *h, uint32_t first,
                                     const uint32_t (*rect)[4], uint32_t n) {
    if (first >= O2N_HELD_SCISSORS || n > O2N_HELD_SCISSORS - first)
        return false;
    if (n) {
        o2n_held_mark(h, O2N_HELD_SCISSOR, ((1u << n) - 1u) << first);
        memcpy(h->scissor_rect[first], rect, n * sizeof(*rect));
    }
    return true;
}
