/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* The watchdog for a game that stops making frames: it writes what each thread is doing, and can relieve threads that starve others. */
#pragma once

#include <stdint.h>

#include "o2n/peek.h"

/* ---- settings from the profile ---- */
/* The memory to add to a report, and the seconds after the first frame at which
   samples are taken (kept as they are unless both are given, in rising order). */
void o2n_stall_setup(const O2nPeek *dumps, uint32_t n, const uint32_t sample_s[2]);
/* ---- running: armed at the first frame, ticked by the service thread ---- */
void o2n_stall_arm(void);
void o2n_stall_tick(void);           /* a frame since the last one? */
void o2n_stall_gap_tick(void);       /* every round of the supervisor: samples of a long frame */
uint64_t o2n_stall_wait_ns(void);    /* how long that may sleep until the next round */
/* ---- relief of starved threads ---- */
void o2n_stall_relief_start(int prio); /* the priority of its thread */
uint64_t o2n_stall_relief_pauses(void);
void o2n_stall_relief_self_test(void);
void o2n_stall_set_main(uint64_t tid); /* the game's main thread, to name it in samples */
/* ---- the end of the run ---- */
void o2n_stall_final(void);
