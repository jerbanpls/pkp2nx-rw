/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* What the settings pages show and change, apart from any user interface: each
   row has a number of choices, the one in effect, and texts. Both apps use it,
   and it is tested on the host. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/config.h"

/* one row made of an option or of a group of them */
typedef struct {
    uint32_t member[O2N_OPTION_MAX]; /* option indices */
    uint32_t count;       /* how many */
    bool group;           /* a "group:value" row */
    int none_member;      /* the choice for none */
    bool swaps;           /* the options swap shaders */
} O2nOptionRow;

/* ---- option rows ---- */

uint32_t o2n_option_rows(const O2nGameInfo *gi, O2nOptionRow *rows, uint32_t cap);
uint32_t o2n_option_row_choices(const O2nOptionRow *row);
/* read and set */
int o2n_option_row_choice(const O2nGameInfo *gi, const O2nConfig *cfg,
                          const O2nOptionRow *row);
bool o2n_option_row_set(const O2nGameInfo *gi, O2nConfig *cfg,
                        const O2nOptionRow *row, int choice);
/* texts of the row, of a choice, and its help */
void o2n_option_row_title(const O2nGameInfo *gi, const O2nOptionRow *row,
                          char *out, size_t outsz);
void o2n_option_row_value(const O2nGameInfo *gi, const O2nConfig *cfg,
                          const O2nOptionRow *row, int choice,
                          char *out, size_t outsz);
/* help */
void o2n_option_row_note(const O2nGameInfo *gi, const O2nConfig *cfg,
                         const O2nOptionRow *row, char *out, size_t outsz);

/* ---- render size ---- */

bool o2n_graphics_rows(const O2nGameInfo *gi);
uint32_t o2n_render_choice(const O2nGameInfo *gi, const O2nConfig *cfg);
void o2n_render_set(const O2nGameInfo *gi, O2nConfig *cfg, uint32_t choice);
/* "1280x720" and the like */
void o2n_size_text(const O2nGameInfo *gi, uint32_t index, char *out, size_t outsz);
void o2n_render_note(const O2nGameInfo *gi, const O2nConfig *cfg,
                     char *out, size_t outsz);
/* ---- upscaling ---- */

uint32_t o2n_upscale_choices(const O2nGameInfo *gi);
uint32_t o2n_upscale_choice(const O2nGameInfo *gi, const O2nConfig *cfg);
void o2n_upscale_set(const O2nGameInfo *gi, O2nConfig *cfg, uint32_t choice);
/* its texts */
void o2n_upscale_value(const O2nGameInfo *gi, uint32_t choice, char *out, size_t outsz);
void o2n_upscale_note(const O2nGameInfo *gi, const O2nConfig *cfg,
                      char *out, size_t outsz);
/* *_inactive: the row has no effect just now */
bool o2n_upscale_inactive(const O2nGameInfo *gi, const O2nConfig *cfg);
/* ---- dynamic resolution and its floor ---- */

void o2n_dynamic_note(const O2nGameInfo *gi, const O2nConfig *cfg,
                      char *out, size_t outsz);
bool o2n_dynamic_inactive(const O2nGameInfo *gi, const O2nConfig *cfg);
/* the lowest size it may go to */
uint32_t o2n_floor_choices(const O2nGameInfo *gi);
uint32_t o2n_floor_choice(const O2nGameInfo *gi, const O2nConfig *cfg);
void o2n_floor_set(const O2nGameInfo *gi, O2nConfig *cfg, uint32_t choice);
/* texts */
void o2n_floor_note(const O2nGameInfo *gi, const O2nConfig *cfg,
                    char *out, size_t outsz);
bool o2n_floor_inactive(const O2nGameInfo *gi, const O2nConfig *cfg);
bool o2n_dynamic_rows(const O2nGameInfo *gi);

/* ---- texture size ---- */

uint32_t o2n_texture_choices(void);
uint32_t o2n_texture_choice(const O2nConfig *cfg);
void o2n_texture_set(O2nConfig *cfg, uint32_t choice);
/* its texts */
void o2n_texture_value(uint32_t choice, char *out, size_t outsz);
void o2n_texture_note(const O2nConfig *cfg, char *out, size_t outsz);

/* ---- frame limit, retry stop and the rest ---- */

const char *o2n_fps_note(const O2nGameInfo *gi, const O2nConfig *cfg);
/* forget choices for options the profile no longer has */
void o2n_config_prune_options(O2nConfig *cfg, const O2nGameInfo *gi);
uint32_t o2n_fps_choice_count(const O2nGameInfo *gi);
uint32_t o2n_fps_choice_value(const O2nGameInfo *gi, uint32_t index);
/* from a value back to its index */
uint32_t o2n_fps_choice_index(const O2nGameInfo *gi, uint32_t fps_limit);
/* retry_stop likewise */
uint32_t o2n_retry_choice_count(void);
uint32_t o2n_retry_choice_value(uint32_t index);
uint32_t o2n_retry_choice_index(uint32_t retry_stop);
