/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* The game's movie player: its media decoder calls are hooked and served by ours. */
#pragma once

#include <stdint.h>

#include "o2n/player.h"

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

extern const O2nPlayer g_o2n_movie_player; /* its sdk is an O2nMovieSdk */
