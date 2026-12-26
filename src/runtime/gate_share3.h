/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* fourth_core = shared: the game's workers may run on the console's core 3 too.
 * Included by gate.c alone, after gate_threads.h, and by the test
 * (tests/share_core3.c). Runs on the game's threads: atomics and raw SVCs only.
 *
 * Core 3 has the graphics service thread and the system's services, and time
 * left. A worker is a thread the game lets run on all cores it knows, at the
 * main thread's priority or below, so that services above that come first. The
 * game is not told of the core: svc_get_core and svc_get_core_mask hide it. */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "gate_threads.h"
#include "o2n/gate.h"

#define GAME_CORES 7ull /* 0 to 2, which an application has here */
#define CORE3 8ull

O2nShare3 g_o2n_share3;
static struct {
    uint32_t refused, rc; /* masks the kernel refused, and its last answer */
} g_share3_said;

static bool share3_used(void)
{
    return g_o2n_share3.used;
}

/* Whether the thread in slot i may have the core now. */
static bool share3_gets(uint32_t i)
{
    const uint64_t given = __atomic_load_n(&g_thread[i].given, __ATOMIC_ACQUIRE);
    return __atomic_load_n(&g_o2n_share3.on, __ATOMIC_ACQUIRE) && given &&
           __atomic_load_n(&g_thread[i].worker, __ATOMIC_ACQUIRE) &&
           (int32_t)(given & LOWEST_PRIO) >= g_o2n_gate.main_prio;
}

/* The slot of the thread with this id; O2N_GATE_MAX_THREADS: none. */
static uint32_t share3_slot(uint64_t id)
{
    uint32_t i = 0;
    while (i < O2N_GATE_MAX_THREADS &&
           (!id || __atomic_load_n(&g_thread[i].given, __ATOMIC_ACQUIRE) >> GIVEN_PRIO_BITS != id)) {
        i++;
    }
    return i;
}

static bool share3_worker(uint32_t i)
{
    return i < O2N_GATE_MAX_THREADS && __atomic_load_n(&g_thread[i].worker, __ATOMIC_ACQUIRE);
}

/* Gives a worker the mask it should have now. The ideal core goes back as the
   kernel says it is: workers have none (-1), and with -3 (keep it) the kernel
   looks for core -1 in the mask and refuses (0xe801). */
static void share3_apply(uint32_t i, uint32_t handle)
{
    s32 ideal = 0;
    u64 was = 0;
    Result rc = svcGetThreadCoreMask(&ideal, &was, handle);
    if (R_SUCCEEDED(rc)) {
        rc = svcSetThreadCoreMask(handle, ideal, (u32)(GAME_CORES | (share3_gets(i) ? CORE3 : 0)));
    }
    if (R_FAILED(rc)) {
        __atomic_store_n(&g_share3_said.rc, rc, __ATOMIC_RELAXED);
        __atomic_fetch_add(&g_share3_said.refused, 1, __ATOMIC_RELAXED);
    }
}

/* Whether the handle in slot i still is the thread noted there. */
static bool share3_same(uint32_t i, uint32_t handle)
{
    const uint64_t id = __atomic_load_n(&g_thread[i].given, __ATOMIC_ACQUIRE) >> GIVEN_PRIO_BITS;
    u64 now = 0;
    return id && R_SUCCEEDED(svcGetThreadId(&now, handle)) && now == id;
}

/* The mask for the kernel when the game gives a thread one. */
static uint64_t share3_mask(uint32_t i, uint64_t asked, uint64_t sent)
{
    if (i < O2N_GATE_MAX_THREADS) {
        __atomic_store_n(&g_thread[i].worker, asked == GAME_CORES, __ATOMIC_RELEASE);
        if (share3_gets(i)) {
            return sent | CORE3;
        }
    }
    return sent;
}

void o2n_gate_share3(bool on)
{
    __atomic_store_n(&g_o2n_share3.on, on, __ATOMIC_RELEASE);
    for (uint32_t i = 0; i < O2N_GATE_MAX_THREADS; i++) {
        const uint32_t handle = __atomic_load_n(&g_thread[i].handle, __ATOMIC_ACQUIRE);
        if (handle && share3_worker(i) && share3_same(i, handle)) {
            share3_apply(i, handle);
        }
    }
}

O2nShare3Count o2n_gate_share3_count(void)
{
    O2nShare3Count n = {.refused = __atomic_load_n(&g_share3_said.refused, __ATOMIC_RELAXED),
                        .rc = __atomic_load_n(&g_share3_said.rc, __ATOMIC_RELAXED)};
    for (uint32_t i = 0; i < O2N_GATE_MAX_THREADS; i++) {
        const uint32_t handle = __atomic_load_n(&g_thread[i].handle, __ATOMIC_ACQUIRE);
        s32 ideal = 0;
        u64 cores = 0;
        if (!handle) {
            continue;
        }
        if (!share3_same(i, handle) || R_FAILED(svcGetThreadCoreMask(&ideal, &cores, handle))) {
            n.unknown++;
        } else if (cores & CORE3) {
            n.there++;
        } else if (share3_worker(i)) {
            n.waiting++;
        } else {
            n.kept++;
        }
    }
    return n;
}
