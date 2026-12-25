/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Waiting a moment for a mutex of the game before asking the kernel to sleep. */
#define O2N_LOCK_WAIT_BIT 0x40000000u /* in the lock word: another thread waits */
#define O2N_LOCK_SPIN_NS 20000u /* the gate looks this long at most */

/* How it went. */
typedef struct {
    uint64_t spent; /* in the clock's ticks */
    uint32_t word;  /* the last value read */
    bool changed;   /* to another value than want; else the time was up */
} O2nLockLook;

/* Watches *word for as long as it is want, up to limit. */
static inline O2nLockLook o2n_lock_spin(const volatile uint32_t *word, uint32_t want,
                                        uint64_t limit, uint64_t (*clock)(void))
{
    const uint64_t start = clock();
    O2nLockLook look = {.word = __atomic_load_n(word, __ATOMIC_ACQUIRE)};
    while ((look.spent = clock() - start) < limit && look.word == want) {
#ifdef __aarch64__
        __asm__ volatile("yield");
#endif
        look.word = __atomic_load_n(word, __ATOMIC_ACQUIRE);
    }
    look.changed = look.word != want;
    return look;
}
