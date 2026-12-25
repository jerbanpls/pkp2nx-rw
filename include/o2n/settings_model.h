/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The rows of a game's settings page, apart from any user interface. A row is a
   list of choices; this says which one is in effect, what to write under it, and
   takes a new one. The settings app shows them, and they are tested on the host. */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/config.h"

typedef enum {
    O2N_ROW_OPTION,    /* an option of the profile, or a group of them */
    O2N_ROW_RENDER,    /* the resolutions, largest first */
    O2N_ROW_UPSCALING,
    O2N_ROW_DYNAMIC,   /* off, on */
    O2N_ROW_FLOOR,     /* the lowest resolution: every size but the largest */
    O2N_ROW_TEXTURE,
    O2N_ROW_FPS,       /* off, then the rates the game can show */
    O2N_ROW_RETRY      /* retry_stop */
} O2nRowKind;

/* A row. The app makes one with only the kind set; option rows come from the
   profile (o2n_option_rows). */
typedef struct {
    O2nRowKind kind;
    /* of an option row */
    uint32_t member[O2N_OPTION_MAX]; /* option indices */
    uint32_t count;       /* how many */
    bool group;           /* a "group:value" row, else a switch */
    uint32_t none_option; /* the option that is on with none of them, its index + 1, or 0 */
    bool swaps;           /* the options swap shaders */
} O2nRow;

/* Room for two or three short sentences. */
#define O2N_ROW_TEXT_MAX 240

typedef struct {
    char s[O2N_ROW_TEXT_MAX];
} O2nText;

typedef struct {
    bool shown;       /* the row is for this game */
    uint32_t choices; /* how many there are */
    uint32_t chosen;  /* the one in effect, from 0 */
    bool idle;        /* without effect just now; the note says why */
    O2nText note;
} O2nRowState;

/* The profile may be NULL (a game that is not set up) for O2N_ROW_TEXTURE, _FPS
   and _RETRY. */
O2nRowState o2n_row_state(const O2nGameInfo *gi, const O2nConfig *cfg, const O2nRow *row);
/* What a choice of the row is called. */
O2nText o2n_row_value(const O2nGameInfo *gi, const O2nRow *row, uint32_t choice);
/* False when settings.ini has no room for the options of the choice. */
bool o2n_row_choose(const O2nGameInfo *gi, O2nConfig *cfg, const O2nRow *row, uint32_t choice);

/* The rows of the profile's options (not the upscalers), and what one is called. */
uint32_t o2n_option_rows(const O2nGameInfo *gi, O2nRow *rows, uint32_t cap);
O2nText o2n_option_title(const O2nGameInfo *gi, const O2nRow *row);

/* Forgets choices for options the profile no longer has. */
void o2n_config_prune_options(O2nConfig *cfg, const O2nGameInfo *gi);
