/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* The game's movie player: its media decoder calls are hooked and served by ours. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/hook.h"

typedef struct {
    uint64_t vtable;                 /* SDK functions and data the hooks use */
    uint64_t signal_event;
    uint64_t create_thread;
    uint64_t start_thread;
    uint64_t set_thread_name;
    uint64_t buf_set_data;
    uint64_t buf_set_range;
    uint64_t buf_data;
    uint64_t buf_capacity;
    uint64_t buf_nvn_sync;
    uint64_t md_set_i32;
    uint64_t md_set_rect;
    uint64_t md_find_i32;
} O2nMovieSdk;

/* names to resolve, and functions to replace */
typedef O2nHookSym O2nMovieSym;

extern const O2nMovieSym g_o2n_movie_syms[];
extern const uint32_t g_o2n_movie_sym_count;
extern const O2nHookDef g_o2n_movie_hooks[];
extern const uint32_t g_o2n_movie_hook_count;

/* ---- start ---- */
void o2n_movie_set_sdk(const O2nMovieSdk *sdk);
bool o2n_movie_start(void);
