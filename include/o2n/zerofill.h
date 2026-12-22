/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define O2N_ZERO_FILL_MIN 0x20000u

typedef struct {
    uint64_t body;
    uint32_t on;
    uint32_t pad;
    uint64_t skipped;
} O2nZeroFill;

_Static_assert(offsetof(O2nZeroFill, body) == 0x00, "hook_asm.s");
_Static_assert(offsetof(O2nZeroFill, on) == 0x08, "hook_asm.s");

extern O2nZeroFill g_o2n_zero_fill;

static inline bool o2n_zero_fill_entry_ok(uint32_t insn)
{
    return (insn & 0xFF00001Fu) == 0xB4000002u;
}

void o2n_memset_entry(void);
void *o2n_memset_orig(void *dst, int c, size_t n);
void *o2n_zero_fill(void *dst, int c, size_t n);
