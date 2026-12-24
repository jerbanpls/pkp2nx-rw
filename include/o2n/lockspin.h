/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#ifndef O2N_LOCKSPIN_H
#define O2N_LOCKSPIN_H

#include <stdbool.h>
#include <stdint.h>

/* Waiting a moment for a mutex of the game before asking the kernel to sleep. */
#define O2N_LOCK_WAIT_BIT 0x40000000u
#define O2N_LOCK_SPIN_NS  20000u     /* longest spin */

/* Spins until *word is no longer want (true) or limit has passed (false). Gives
   the last value read and the time it took, both in either case. */
static inline bool o2n_lock_spin(const volatile uint32_t *word, uint32_t want, uint64_t limit,
                                 uint64_t (*clock)(void), uint64_t *spent, uint32_t *seen)
{
    const uint64_t start = clock();
    *seen = __atomic_load_n(word, __ATOMIC_ACQUIRE);
    while ((*spent = clock() - start) < limit && *seen == want) {
#ifdef __aarch64__
        __asm__ volatile("yield" ::: "memory");
#endif
        *seen = __atomic_load_n(word, __ATOMIC_ACQUIRE);
    }
    return *seen != want;
}

#endif
