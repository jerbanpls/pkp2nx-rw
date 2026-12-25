/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The game's large memsets of zero skip memory that is already zero because it has none. This is the smallest fill looked at. */
#define O2N_ZERO_FILL_MIN (128u << 10)

typedef struct {
    uint64_t body;                   /* the real memset, past its first instruction; 0: not hooked */
    uint64_t large;                  /* where a zero fill of O2N_ZERO_FILL_MIN or more goes: body, or o2n_zero_fill */
    uint64_t skipped;                /* bytes not written */
} O2nZeroFill;

_Static_assert(offsetof(O2nZeroFill, body) == 0x00, "hook_asm.s");
_Static_assert(offsetof(O2nZeroFill, large) == 0x08, "hook_asm.s");

extern O2nZeroFill g_o2n_zero_fill;

/* Whether the hook may replace this first instruction of the real memset. */
bool o2n_zero_fill_can_hook(uint32_t first);
/* It did; body is the second instruction's address. */
void o2n_zero_fill_hooked(uint64_t body);
/* From now on large zero fills leave alone what has no memory. */
void o2n_zero_fill_start(void);

/* In hook_asm.s: where the hook leads, and the real memset for the runtime. */
void *o2n_memset_entry(void *dst, int value, size_t n);
void *o2n_memset_orig(void *dst, int value, size_t n);
/* Ours, entered by a jump from the hook with memset's own registers: a zero fill of
   [start, +size), answers start. */
uint64_t o2n_zero_fill(uint64_t start, uint32_t zero, uint64_t size);
