/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdbool.h>
#include <stddef.h>

void *o2n_gpu_arena_alloc(size_t align, size_t size);
void o2n_gpu_arena_free(void *p);
bool o2n_gpu_arena_owns(const void *p);
void o2n_gpu_arena_trim(void);
void o2n_gpu_arena_spill_hooks(void);
