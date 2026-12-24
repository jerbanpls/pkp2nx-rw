/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* A lock in one word, for the game's threads: 0 is free, 1 is taken. Whoever
   does not get it sleeps in the kernel, not in a loop as with o2n/spin.h, so
   its holder may run at a lower priority and may take long. */
#pragma once

#include <switch/kernel/svc.h>
#include <switch/types.h>

#include <stdbool.h>
#include <stdint.h>

static inline bool word_lock_try(uint32_t *word)
{
    uint32_t free = 0;
    return __atomic_compare_exchange_n(word, &free, 1u, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}

/* Until it is let go, or everybody is woken: try again after it. */
static inline void word_lock_sleep(uint32_t *word)
{
    svcWaitForAddress(word, ArbitrationType_WaitIfEqual, 1, -1);
}

static inline void word_lock_take(uint32_t *word)
{
    while (!word_lock_try(word)) {
        word_lock_sleep(word);
    }
}

static inline void word_lock_drop(uint32_t *word)
{
    __atomic_store_n(word, 0u, __ATOMIC_RELEASE);
    svcSignalToAddress(word, SignalType_Signal, 0, 1);
}
