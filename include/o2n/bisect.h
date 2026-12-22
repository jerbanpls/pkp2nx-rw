/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#ifndef O2N_BISECT_H
#define O2N_BISECT_H

/* Finding one bad shader out of many (game.ini gpu_bisect): in each phase
   some of the keys are left out, so the phases that look right name the key. */

#include <stdbool.h>
#include <stdint.h>

/* Most shader keys one search can hold. */
#define O2N_BISECT_MAX 256u

/* Reads keys from the text of one line and appends them to keys[*n ..max). */
bool o2n_bisect_add_keys(const char *line, uint64_t *keys, uint32_t *n, uint32_t max);

/* How many phases n keys need, and whether a phase leaves out the key at index. */
uint32_t o2n_bisect_phases(uint32_t n);
bool o2n_bisect_skips(uint32_t phase, uint32_t index);

#endif
