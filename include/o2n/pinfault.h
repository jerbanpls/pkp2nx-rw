/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Faults on memory that a call in flight has pinned: helper threads wait until it is free. */
#define O2N_PIN_POLL_NS 2000000ull
#define O2N_PIN_HELPERS 3

typedef struct {
    uint64_t faults;                 /* handled */
    uint64_t refused;                /* not ours */
    uint64_t gave_up;                /* waited too long */
    uint64_t longest_ns;             /* longest wait */
    uint64_t last_far;               /* last address */
} O2nPinStat;

extern O2nPinStat g_o2n_pin_stat;

bool o2n_pin_start(void);            /* the helpers */
/* from the fault handler */
uint32_t o2n_pinned_fault(const uint8_t *frame, uint32_t esr);
