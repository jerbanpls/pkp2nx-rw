/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define O2N_PIN_POLL_NS 2000000ull
#define O2N_PIN_HELPERS 3

typedef struct {
    uint64_t faults;
    uint64_t refused;
    uint64_t gave_up;
    uint64_t longest_ns;
    uint64_t last_far;
} O2nPinStat;

extern O2nPinStat g_o2n_pin_stat;

bool o2n_pin_start(void);
uint32_t o2n_pinned_fault(const uint8_t *frame, uint32_t esr);
