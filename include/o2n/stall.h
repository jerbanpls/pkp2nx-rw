/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* The watchdog for a game that stops making frames: it writes what each thread is doing, and can relieve threads that starve others. */
#pragma once

#include <stdint.h>

#include "o2n/peek.h"

/* ---- settings from the profile ---- */
void o2n_stall_set_dumps(const O2nPeek *p, uint32_t n);
void o2n_stall_set_samples(uint32_t s1, uint32_t s2);
/* ---- running: armed at the first frame, ticked by the service thread ---- */
void o2n_stall_arm(void);
void o2n_stall_tick(void);
void o2n_stall_set_main(uint64_t tid); /* the game's main thread */
void o2n_stall_gap_tick(void);       /* short gaps */
/* ---- relief of starved threads ---- */
void o2n_stall_relief_self_test(void);
void o2n_stall_relief_start(int prio);
uint64_t o2n_stall_relief_pauses(void);
uint64_t o2n_stall_wait_ns(void);    /* time waited, and the report at the end */
void o2n_stall_final(void);
