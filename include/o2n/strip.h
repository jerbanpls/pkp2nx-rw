/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The strip the game shows while it loads a world, for loading_screen = ditto:
   how to tell it on the game's picture, and the file one showing of it is kept
   in on the player's own card. No console calls, so tests/test_strip.c runs
   it on the PC; src/runtime/strip_file.c has the file and the thread, and
   src/runtime/nvn_dk.c copies it from the game's picture and shows it.

   The file: O2nStripHead, then for each picture its time and size (4 bytes
   each) and its bands. A band is how long it is unpacked and packed (2 bytes
   each), then LZ4, or the bytes as they are when both are the same. Unpacked
   it is pixels to leave (2 bytes), pixels that change (2 bytes) and those as
   R, G, B, again and again. The first picture changes a black one. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/codec.h"
#include "o2n/loading.h"

/* Rows of a picture of O2N_LOADING_W x O2N_LOADING_H. The strip is on 160 to
   412; the rows around it are black, and tell that it is the strip. */
#define O2N_STRIP_Y 156u
#define O2N_STRIP_H 260u
#define O2N_STRIP_PIXELS (O2N_LOADING_W * O2N_STRIP_H)

#define O2N_STRIP_BANDS 20u
#define O2N_STRIP_BAND (O2N_STRIP_PIXELS / O2N_STRIP_BANDS)
/* So few pixels that stay between two changes are written with them. */
#define O2N_STRIP_JOIN 8u
#define O2N_STRIP_BAND_MAX (O2N_STRIP_BAND * 3u + (O2N_STRIP_BAND / O2N_STRIP_JOIN + 1u) * 4u)
#define O2N_STRIP_PICTURE_MAX (8u + O2N_STRIP_BANDS * (4u + O2N_STRIP_BAND_MAX))

/* A recording is no larger and no longer than this, and no shorter. */
#define O2N_STRIP_FILE_MAX (8u << 20)
#define O2N_STRIP_MS_MAX 24000u
#define O2N_STRIP_MS_MIN 5000u
#define O2N_STRIP_STEP_MS 33u
/* Black between two showings. */
#define O2N_STRIP_GAP_MS 500u

typedef struct {
    char magic[4]; /* "PKD1" */
    uint16_t w, y, h, bands;
    uint32_t pictures, ms, bytes; /* bytes: after this head */
} O2nStripHead;

/* Whether the samples of the game's picture (o2n/loading.h, the grid) are
   black and lit where they are with the strip on it. */
bool o2n_strip_grid(const bool lit[O2N_LOADING_GRID]);
/* The same for the rows O2N_STRIP_Y on of a whole picture. */
bool o2n_strip_there(const uint32_t *px);

/* --- writing --- */
typedef struct {
    uint32_t ref[O2N_STRIP_PIXELS]; /* what a reader has so far; all 0 at first */
    uint32_t dim[O2N_STRIP_BAND];
    uint8_t raw[O2N_STRIP_BAND_MAX];
    uint16_t tab[1u << O2N_LZ4_HASH_LOG]; /* the compressor's */
    uint8_t out[O2N_STRIP_PICTURE_MAX];
} O2nStripPacker;

/* The next picture at ms into p->out; its size. */
size_t o2n_strip_pack(O2nStripPacker *p, const uint32_t *px, uint32_t ms);
/* The same with the last picture again, only num / den as bright. */
size_t o2n_strip_pack_dim(O2nStripPacker *p, uint32_t num, uint32_t den, uint32_t ms);
/* Whether the last picture was dark already. */
bool o2n_strip_dark(const O2nStripPacker *p);

/* --- showing --- */
typedef struct {
    const uint8_t *data;
    uint32_t bytes, pictures, ms;
} O2nStrip;

typedef struct {
    uint64_t round;   /* which showing, from 1; 0: px holds nothing yet */
    uint32_t picture; /* the next one */
    uint32_t at;      /* its place in the data */
} O2nStripPlace;

typedef enum { O2N_STRIP_SAME, O2N_STRIP_CHANGED, O2N_STRIP_BAD } O2nStripStep;

/* A whole file; false: damaged, or not one. */
bool o2n_strip_open(O2nStrip *s, const uint8_t *file, size_t size);
/* Brings px, O2N_STRIP_PIXELS that belong to place, on to ms. After a long
   wait it takes a few calls to catch up. work: O2N_STRIP_BAND_MAX bytes. */
O2nStripStep o2n_strip_show(const O2nStrip *s, O2nStripPlace *place, uint32_t *px, uint8_t *work,
                            uint64_t ms);
