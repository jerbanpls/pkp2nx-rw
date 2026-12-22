/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/config.h"

typedef struct {
    uint32_t member[O2N_OPTION_MAX];
    uint32_t count;
    bool group;
    int none_member;
    bool swaps;
} O2nOptionRow;

uint32_t o2n_option_rows(const O2nGameInfo *gi, O2nOptionRow *rows, uint32_t cap);
uint32_t o2n_option_row_choices(const O2nOptionRow *row);
int o2n_option_row_choice(const O2nGameInfo *gi, const O2nConfig *cfg,
                          const O2nOptionRow *row);
bool o2n_option_row_set(const O2nGameInfo *gi, O2nConfig *cfg,
                        const O2nOptionRow *row, int choice);
void o2n_option_row_title(const O2nGameInfo *gi, const O2nOptionRow *row,
                          char *out, size_t outsz);
void o2n_option_row_value(const O2nGameInfo *gi, const O2nConfig *cfg,
                          const O2nOptionRow *row, int choice,
                          char *out, size_t outsz);
void o2n_option_row_note(const O2nGameInfo *gi, const O2nConfig *cfg,
                         const O2nOptionRow *row, char *out, size_t outsz);

bool o2n_graphics_rows(const O2nGameInfo *gi);
uint32_t o2n_render_choice(const O2nGameInfo *gi, const O2nConfig *cfg);
void o2n_render_set(const O2nGameInfo *gi, O2nConfig *cfg, uint32_t choice);
void o2n_size_text(const O2nGameInfo *gi, uint32_t index, char *out, size_t outsz);
void o2n_render_note(const O2nGameInfo *gi, const O2nConfig *cfg,
                     char *out, size_t outsz);
uint32_t o2n_upscale_choices(const O2nGameInfo *gi);
uint32_t o2n_upscale_choice(const O2nGameInfo *gi, const O2nConfig *cfg);
void o2n_upscale_set(const O2nGameInfo *gi, O2nConfig *cfg, uint32_t choice);
void o2n_upscale_value(const O2nGameInfo *gi, uint32_t choice, char *out, size_t outsz);
void o2n_upscale_note(const O2nGameInfo *gi, const O2nConfig *cfg,
                      char *out, size_t outsz);
bool o2n_upscale_inactive(const O2nGameInfo *gi, const O2nConfig *cfg);
void o2n_dynamic_note(const O2nGameInfo *gi, const O2nConfig *cfg,
                      char *out, size_t outsz);
bool o2n_dynamic_inactive(const O2nGameInfo *gi, const O2nConfig *cfg);
uint32_t o2n_floor_choices(const O2nGameInfo *gi);
uint32_t o2n_floor_choice(const O2nGameInfo *gi, const O2nConfig *cfg);
void o2n_floor_set(const O2nGameInfo *gi, O2nConfig *cfg, uint32_t choice);
void o2n_floor_note(const O2nGameInfo *gi, const O2nConfig *cfg,
                    char *out, size_t outsz);
bool o2n_floor_inactive(const O2nGameInfo *gi, const O2nConfig *cfg);
bool o2n_dynamic_rows(const O2nGameInfo *gi);

uint32_t o2n_texture_choices(void);
uint32_t o2n_texture_choice(const O2nConfig *cfg);
void o2n_texture_set(O2nConfig *cfg, uint32_t choice);
void o2n_texture_value(uint32_t choice, char *out, size_t outsz);
void o2n_texture_note(const O2nConfig *cfg, char *out, size_t outsz);

const char *o2n_fps_note(const O2nGameInfo *gi, const O2nConfig *cfg);
void o2n_config_prune_options(O2nConfig *cfg, const O2nGameInfo *gi);
uint32_t o2n_fps_choice_count(const O2nGameInfo *gi);
uint32_t o2n_fps_choice_value(const O2nGameInfo *gi, uint32_t index);
uint32_t o2n_fps_choice_index(const O2nGameInfo *gi, uint32_t fps_limit);
uint32_t o2n_retry_choice_count(void);
uint32_t o2n_retry_choice_value(uint32_t index);
uint32_t o2n_retry_choice_index(uint32_t retry_stop);
