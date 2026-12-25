/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* The game's video decoder, replaced by hooks into its SDK. */
#pragma once

#include <stdint.h>

#include "o2n/player.h"

typedef struct {
    uint64_t create_system_event;    /* SDK functions the hooks use */
    uint64_t signal_system_event;
    uint64_t clear_system_event;
    uint64_t destroy_system_event;
    uint64_t holder_system_event;
    uint64_t trywait_system_event;
    uint64_t create_thread;
    uint64_t start_thread;
    uint64_t set_thread_name;
} O2nVdecSdk;

extern const O2nPlayer g_o2n_vdec_player; /* its sdk is an O2nVdecSdk */
