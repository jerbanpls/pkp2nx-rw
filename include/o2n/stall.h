/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdint.h>

#include "o2n/peek.h"

void o2n_stall_set_dumps(const O2nPeek *p, uint32_t n);
void o2n_stall_set_samples(uint32_t s1, uint32_t s2);
void o2n_stall_arm(void);
void o2n_stall_tick(void);
void o2n_stall_set_main(uint64_t tid);
void o2n_stall_gap_tick(void);
void o2n_stall_relief_self_test(void);
void o2n_stall_relief_start(int prio);
uint64_t o2n_stall_relief_pauses(void);
uint64_t o2n_stall_wait_ns(void);
void o2n_stall_final(void);
