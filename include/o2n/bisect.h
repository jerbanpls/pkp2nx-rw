/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#ifndef O2N_BISECT_H
#define O2N_BISECT_H

#include <stdbool.h>
#include <stdint.h>

#define O2N_BISECT_MAX 256u

uint32_t o2n_bisect_phases(uint32_t n);
bool o2n_bisect_skips(uint32_t phase, uint32_t index);
bool o2n_bisect_add_keys(const char *s, uint64_t *keys, uint32_t *n, uint32_t max);

#endif
