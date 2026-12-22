/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdint.h>

#define O2N_DITHER_THRESHOLD 0.499f

uint32_t o2n_dither_flatten(uint8_t *c, uint32_t n, uint32_t *first);
