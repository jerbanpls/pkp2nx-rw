/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#ifndef O2N_LOCKSPIN_H
#define O2N_LOCKSPIN_H

#include <stdbool.h>
#include <stdint.h>

/* Waiting a moment for a mutex of the game before asking the kernel to sleep. */
#define O2N_LOCK_WAIT_BIT 0x40000000u
#define O2N_LOCK_SPIN_NS  20000u     /* longest spin */

/* spin while *word is want; true: it changed. spent: time taken, seen: the last value. */
static inline bool o2n_lock_spin(const volatile uint32_t *word, uint32_t want, uint64_t limit,
                                 uint64_t (*clock)(void), uint64_t *spent, uint32_t *seen)
{
    uint64_t t0 = clock();
    for (;;) {
        uint32_t v = __atomic_load_n(word, __ATOMIC_ACQUIRE);
        if (v != want) {
            *spent = clock() - t0;
            *seen  = v;
            return true;
        }
        uint64_t d = clock() - t0;
        if (d >= limit) {
            *spent = d;
            *seen  = v;
            return false;
        }
#ifdef __aarch64__
        __asm__ volatile("yield" ::: "memory");
#endif
    }
}

#endif
