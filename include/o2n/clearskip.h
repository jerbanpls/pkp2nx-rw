/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Leaving out a clear that repeats the one before it: same targets, same
   values, inside the area already cleared, nothing drawn in between. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* The most bytes of targets and of values that are compared; a clear with more
   is never left out. */
enum { O2N_CS_TARGETS_MAX = 256, O2N_CS_VALUES_MAX = 32 };

/* A cleared rectangle: its corner and size. */
typedef struct {
    uint32_t x, y, w, h;
} O2nClearArea;

/* The last clear that was sent. */
typedef struct {
    bool armed; /* there is one; cleared by whoever writes the targets */

    /* Bytes used of the two copies below, then the copies. */
    uint32_t targets_size, values_size;
    uint8_t targets[O2N_CS_TARGETS_MAX], values[O2N_CS_VALUES_MAX];
    O2nClearArea area;
} O2nClearSkip;

/* The game binds render targets; keeps the clear only if they are the same. */
void o2n_cs_bind(O2nClearSkip *s, const void *targets, uint32_t size);
/* A clear is asked for: true if it can be left out, else it is noted. When it
   is not known what is cleared, set armed to false instead. */
bool o2n_cs_clear(O2nClearSkip *s, const void *targets, uint32_t targets_size, const void *values,
                  uint32_t values_size, O2nClearArea area);
