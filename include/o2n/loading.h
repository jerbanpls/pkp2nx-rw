/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The loading screen (settings.ini loading_screen): what the picture is, when
   it is up, and its bar. No console calls, so tests/test_loading.c runs it on
   the PC; src/runtime/nvn_dk.c puts it over the game's picture. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define O2N_LOADING_W 1280u
#define O2N_LOADING_H 720u
#define O2N_LOADING_PIXELS (O2N_LOADING_W * O2N_LOADING_H)

/* The part of the picture that changes: the bar and the flower at its end. */
#define O2N_LOADING_BAR_X 368u
#define O2N_LOADING_BAR_Y 446u
#define O2N_LOADING_BAR_W 544u
#define O2N_LOADING_BAR_H 56u

/* The samples of the game's picture the check looks at. */
#define O2N_LOADING_GRID_W 16u
#define O2N_LOADING_GRID_H 9u
#define O2N_LOADING_GRID (O2N_LOADING_GRID_W * O2N_LOADING_GRID_H)

/* A packed picture (scripts/pack-loading.py) to RGBA8. The last quarter of px
   is used on the way. False: damaged. */
bool o2n_loading_unpack(const uint8_t *packed, size_t size, uint32_t *px);

/* The bar's part of the picture into px. rows: the picture's rows from
   O2N_LOADING_BAR_Y on. done: 0 to 1000; ms turns the flower. */
void o2n_loading_bar(uint32_t *px, const uint32_t *rows, bool dark, uint32_t done, uint64_t ms);

/* Whether sample i of the grid counts: not in the corner of the game's own
   small loading figure. */
bool o2n_loading_counts(uint32_t i);

typedef struct {
    bool up;            /* show it on the next present */
    bool over;          /* for the rest of the run */
    bool lit;           /* the last look saw a real picture */
    uint64_t changed;   /* when lit changed, ms since the first present */
    uint32_t looks;     /* in a row that saw the same */
    uint64_t total;     /* bytes read until the end of the last start; 0: not known */
    uint32_t done;      /* the bar, 0 to 1000; it never goes back */
} O2nLoading;

void o2n_loading_start(O2nLoading *l, uint64_t last_total);
/* A look at the game's picture at ms: is something else than black on it? */
void o2n_loading_look(O2nLoading *l, bool lit, uint64_t ms);
/* The bar at ms with so many bytes read, and the end for lack of time. */
uint32_t o2n_loading_progress(O2nLoading *l, uint64_t bytes, uint64_t ms);
