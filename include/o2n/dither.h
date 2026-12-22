/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Turning a shader's ordered dither off (game.ini gpu_ordered_dither = flat). */
#pragma once

#include <stdint.h>

/* The value every entry of a dither pattern is set to. */
#define O2N_DITHER_THRESHOLD 0.499f

/* Looks for dither patterns in n bytes of shader constants and flattens
   them: how many it found, and in *first the offset of the first one. */
uint32_t o2n_dither_flatten(uint8_t *constants, uint32_t n, uint32_t *first);
