/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdatomic.h>
#include <stdbool.h>

#define O2N_SPIN_INIT {0} /* free, as zeroed memory is */

typedef struct {
    atomic_int v;
} O2nSpin;

/* Lets other threads have the core; nothing off the console (util.c). */
void o2n_spin_yield(void);

static inline void o2n_spin_lock(O2nSpin *l)
{
    unsigned spins = 0;
    while (atomic_exchange_explicit(&l->v, 1, memory_order_acquire) != 0) {
        if (++spins == 64) {
            spins = 0;
            o2n_spin_yield(); /* the holder may be waiting for this core */
        }
    }
}

static inline bool o2n_spin_trylock(O2nSpin *l)
{
    return atomic_exchange_explicit(&l->v, 1, memory_order_acquire) == 0;
}

static inline void o2n_spin_unlock(O2nSpin *l)
{
    atomic_store_explicit(&l->v, 0, memory_order_release);
}
