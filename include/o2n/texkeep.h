/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#ifndef O2N_TEXKEEP_H
#define O2N_TEXKEEP_H

#include <stdbool.h>
#include <stdint.h>

#define O2N_TEX_KEEP 2048u

typedef struct {
    uint32_t slot[O2N_TEX_KEEP];
    uint64_t n;
} O2nTexKeep;

uint32_t o2n_tex_keep_add(O2nTexKeep *k, uint32_t slot);
uint32_t o2n_tex_keep_drop(O2nTexKeep *k, bool (*drop)(uint32_t slot, void *arg), void *arg);

#endif
