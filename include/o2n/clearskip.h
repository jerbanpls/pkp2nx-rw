/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define O2N_CS_TARGETS_MAX 256u
#define O2N_CS_VALUES_MAX  32u

typedef struct {
    bool armed;
    uint32_t targets_size;
    uint32_t values_size;
    uint8_t targets[O2N_CS_TARGETS_MAX];
    uint8_t values[O2N_CS_VALUES_MAX];
    uint64_t x0;
    uint64_t y0;
    uint64_t x1;
    uint64_t y1;
} O2nClearSkip;

void o2n_cs_reset(O2nClearSkip *s);
void o2n_cs_bind(O2nClearSkip *s, const void *targets, uint32_t size);
bool o2n_cs_clear(O2nClearSkip *s, const void *targets, uint32_t targets_size, const void *values,
                  uint32_t values_size, bool have_scissor, uint32_t x, uint32_t y, uint32_t w,
                  uint32_t h);
