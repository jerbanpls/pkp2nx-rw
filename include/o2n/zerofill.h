/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The game's large memsets of zero skip memory that is already zero because it has none. This is the smallest fill looked at. */
#define O2N_ZERO_FILL_MIN 0x20000u

typedef struct {
    uint64_t body;                   /* the real memset, past its first instruction */
    uint32_t on;                     /* hooked */
    uint32_t pad;
    uint64_t skipped;                /* bytes not written */
} O2nZeroFill;

_Static_assert(offsetof(O2nZeroFill, body) == 0x00, "hook_asm.s");
_Static_assert(offsetof(O2nZeroFill, on) == 0x08, "hook_asm.s");

extern O2nZeroFill g_o2n_zero_fill;

/* The hook replaces the first instruction, which must be a cbz of x2 (the size);
   where it goes to does not matter. */
static inline bool o2n_zero_fill_entry_ok(uint32_t insn)
{
    const uint32_t opcode = insn >> 24, reg = insn & 0x1Fu;
    return opcode == 0xB4u && reg == 2u;
}

void o2n_memset_entry(void);         /* hook entry */
void *o2n_memset_orig(void *dst, int c, size_t n); /* the game's own */
/* Ours, entered by a jump from the hook with memset's own registers: a zero fill of
   [start, +size), answers start. */
uint64_t o2n_zero_fill(uint64_t start, uint32_t zero, uint64_t size);
