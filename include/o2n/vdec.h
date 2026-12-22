/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* The game's video decoder, replaced by hooks into its SDK. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/hook.h"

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

/* names to resolve, and functions to replace */
extern const O2nHookSym g_o2n_vdec_syms[];
extern const uint32_t g_o2n_vdec_sym_count;
extern const O2nHookDef g_o2n_vdec_hooks[];
extern const bool g_o2n_vdec_hook_optional[];
extern const uint32_t g_o2n_vdec_hook_count;

/* ---- start ---- */
void o2n_vdec_set_sdk(const O2nVdecSdk *sdk);
bool o2n_vdec_start(void);
