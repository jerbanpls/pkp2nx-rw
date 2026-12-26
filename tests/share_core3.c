/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Which game threads get the console's core 3 (fourth_core = shared):
 * src/runtime/gate_share3.h as it is, over a small kernel that keeps masks the
 * way Horizon does. test_share_core3.py builds and runs this. */

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* ---- the kernel, by libnx's names ---- */

typedef uint32_t u32, Result;
typedef uint64_t u64;
typedef int32_t s32;

static inline bool R_SUCCEEDED(Result rc)
{
    return rc == 0;
}

static inline bool R_FAILED(Result rc)
{
    return !R_SUCCEEDED(rc);
}

static const u32 CUR_THREAD_HANDLE = 0xFFFF8000; /* never asked for here */

enum { REFUSED = 0xE001, WRONG_IDEAL = 0xE801, THREADS = 8 };

/* Thread n has the handle 0x100 + n and the id 2000 + n + 100 * k_life[n]. */
static struct {
    s32 prio, ideal;
    u64 mask;
} k_thread[THREADS];
static int k_life[THREADS]; /* its handle stands for the nth thread */

static int thread_of(u32 handle)
{
    return handle >= 0x100 && handle < 0x100 + THREADS ? (int)handle - 0x100 : -1;
}

static Result svcGetThreadId(u64 *id, u32 handle)
{
    const int n = thread_of(handle);
    if (n < 0) {
        return REFUSED;
    }
    *id = 2000u + (u64)n + 100u * (u64)k_life[n];
    return 0;
}

static Result svcGetThreadPriority(s32 *prio, u32 handle)
{
    *prio = k_thread[thread_of(handle)].prio;
    return 0;
}

static Result svcGetThreadCoreMask(s32 *ideal, u64 *mask, u32 handle)
{
    const int n = thread_of(handle);
    if (n < 0) {
        return REFUSED;
    }
    *ideal = k_thread[n].ideal;
    *mask = k_thread[n].mask;
    return 0;
}

static Result svcSetThreadCoreMask(u32 handle, s32 ideal, u32 mask)
{
    const int n = thread_of(handle);
    if (n < 0 || !mask || mask > 15) {
        return REFUSED;
    }
    if (ideal != -1 && (ideal < 0 || !(mask >> ideal & 1))) {
        return WRONG_IDEAL;
    }
    k_thread[n].ideal = ideal;
    k_thread[n].mask = mask;
    return 0;
}

#include "gate_share3.h"

O2nGateConfig g_o2n_gate;

static int wrong;

static void expect(const char *what, uint64_t got, uint64_t want)
{
    if (got != want) {
        wrong++;
        printf("%s: 0x%lx, not 0x%lx\n", what, (unsigned long)got, (unsigned long)want);
    }
}

/* A thread the game makes: its cores as gate.c passes the call on. */
static void make(int n, s32 prio, uint64_t asked)
{
    const uint32_t handle = 0x100u + (uint32_t)n;
    u64 id = 0;
    k_thread[n].prio = prio;
    k_thread[n].ideal = -1;
    k_thread[n].mask = 1;
    threads_note(handle);
    svcGetThreadId(&id, handle);
    const uint64_t sent = share3_mask(share3_slot(id), asked, asked);
    svcSetThreadCoreMask(handle, asked == GAME_CORES ? -1 : 0, (u32)sent);
}

static void game_gives(int n, uint32_t prio)
{
    u64 id = 0;
    svcGetThreadId(&id, 0x100u + (uint32_t)n);
    threads_give(id, prio);
    share3_apply(share3_slot(id), 0x100u + (uint32_t)n);
}

int main(void)
{
    g_o2n_gate.main_prio = 44;
    g_o2n_share3.used = true;
    make(0, 44, 1);          /* the main thread: its core is the game's choice */
    make(1, 50, GAME_CORES); /* a worker */
    make(2, 30, GAME_CORES); /* more urgent than the main thread */
    make(3, 44, GAME_CORES); /* as urgent */
    expect("off, worker", k_thread[1].mask, 7);

    o2n_gate_share3(true);
    expect("on, main thread", k_thread[0].mask, 1);
    expect("on, worker", k_thread[1].mask, 15);
    expect("on, urgent", k_thread[2].mask, 7);
    expect("on, equal", k_thread[3].mask, 15);
    make(4, 50, GAME_CORES);
    expect("made while on", k_thread[4].mask, 15);

    O2nShare3Count n = o2n_gate_share3_count();
    expect("there", n.there, 3);
    expect("waiting", n.waiting, 1);
    expect("kept", n.kept, 1);
    expect("unknown", n.unknown, 0);

    expect("in use", share3_used(), true);
    game_gives(1, 20);
    expect("made urgent", k_thread[1].mask, 7);
    game_gives(1, 50);
    expect("and back", k_thread[1].mask, 15);

    /* A handle the kernel used again is another thread: left alone. */
    k_life[4]++;
    k_thread[4].mask = 2;
    o2n_gate_share3(false);
    expect("off again", k_thread[1].mask, 7);
    expect("another thread's handle", k_thread[4].mask, 2);
    expect("counted as unknown", o2n_gate_share3_count().unknown, 1);
    expect("refused", o2n_gate_share3_count().refused, 0);

    /* A slot used again starts as no worker. */
    threads_forget(0x101);
    k_life[1]++;
    k_thread[1].mask = 7;
    threads_note(0x101);
    o2n_gate_share3(true);
    expect("new in an old slot", k_thread[1].mask, 7);
    return wrong != 0;
}
