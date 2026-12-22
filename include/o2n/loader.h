/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/nso.h"

/* Services of the process itself that loading a game needs. */
#define O2N_LAUNCHER_HEAP (80ULL << 20)
#define O2N_HEAP_ALIGN    0x200000ULL /* 2 MiB */

uint32_t o2n_loader_self(uint32_t *out_rc); /* own process handle */
uint32_t o2n_sm_reopen(void);        /* service manager again */
/* ---- heap ---- */
uint32_t o2n_heap_set_extra(uint64_t extra, uint64_t *extra_base);
uint64_t o2n_heap_base(void);
/* ---- modules ---- */
void o2n_loader_launcher_image(uint64_t *start, uint64_t *end);
uint32_t o2n_loader_protect_module(uint64_t base, const O2nNsoHeader *h, uint64_t size);
uint32_t o2n_loader_unmap_module(uint64_t dst, uint64_t src, const O2nNsoHeader *h, uint64_t size);
