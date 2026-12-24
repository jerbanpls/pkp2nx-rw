/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The priority of a game thread while it waits for the graphics service
 * thread. Included by gfx.c alone, after libnx's svc.h, and by the test
 * (tests/caller_priority.c). Runs on the game's threads.
 *
 * Such a thread is raised for the wait: when the answer comes it must get its
 * core back from the game's other threads of the same priority, which Horizon
 * does not interrupt. Then it is lowered again, and caller_priority in game.ini
 * says to what:
 *
 * current  what svcGetThreadPriority said before. For a thread that holds a
 *          mutex this can be the priority of one that waits for the mutex, lent
 *          by the kernel; svcSetThreadPriority then makes the loan permanent.
 * own      what the game gave it, from the gate's list (gate_threads.h). A
 *          thread far down would keep the mailbox from more important ones, so
 *          it goes above the game's main thread, and before it takes the
 *          mailbox. A thread that is not in the list (the runtime's) is
 *          treated as with current. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/gate.h"
#include "o2n/log.h"

#define NOT_RAISED (-1)
#define LOWER_TRIES 4

static bool g_prio_own; /* caller_priority = own */

/* What the game gave the calling thread; -1: not known, or not to be used. */
static int32_t prio_given(uint64_t *tid)
{
    return g_prio_own ? o2n_gate_own_priority(tid) : -1;
}

/* Raises the calling thread. The result is for prio_lower: what it ran at, or
   NOT_RAISED. */
static int32_t prio_raise_as(bool listed)
{
    s32 ran_at;
    if (R_FAILED(svcGetThreadPriority(&ran_at, CUR_THREAD_HANDLE)) || ran_at < 1) {
        return NOT_RAISED; /* 0 is the top */
    }
    int32_t wait_at = ran_at - 1;
    const int32_t main_prio = g_o2n_gate.main_prio;
    if (listed && main_prio > 1 && wait_at >= main_prio) {
        wait_at = main_prio - 1;
    }
    const Result rc = svcSetThreadPriority(CUR_THREAD_HANDLE, (u32)wait_at);
    if (R_SUCCEEDED(rc)) {
        return ran_at;
    }
    static bool told;
    if (!__atomic_exchange_n(&told, true, __ATOMIC_RELAXED)) {
        O2N_INFO("gfx: a thread that waits for the service thread stays at priority %d: the "
                 "kernel answered 0x%x to one of %d",
                 ran_at, rc, wait_at);
    }
    return NOT_RAISED;
}

static int32_t prio_raise(void)
{
    return prio_raise_as(prio_given(NULL) >= 0);
}

/* Before the mailbox is taken. Only for a thread that could hold up the main
   thread there: that one, and the presenting one just below it, are raised
   when they have to sleep. */
static int32_t prio_raise_early(void)
{
    return prio_given(NULL) > g_o2n_gate.main_prio + 1 ? prio_raise_as(true) : NOT_RAISED;
}

static void prio_note_loan(uint64_t tid, int32_t ran_at, int32_t given)
{
    static uint64_t loans;
    const uint64_t n = __atomic_add_fetch(&loans, 1, __ATOMIC_RELAXED);
    if (n == 3 || !(n & (n - 1))) { /* 1 to 4, then at every doubling */
        O2N_INFO("gfx: thread %lu ran at a lent priority, %d, as it began to wait for the service "
                 "thread; it goes back to the game's %d (time %lu, all threads counted)",
                 (unsigned long)tid, ran_at, given, (unsigned long)n);
    }
}

/* Lowers the calling thread again, after prio_raise returned ran_at. */
static void prio_lower(int32_t ran_at)
{
    if (ran_at == NOT_RAISED) {
        return;
    }
    uint64_t tid = 0;
    int32_t given = prio_given(&tid);
    if (given < 0) {
        /* A thread that stands elsewhere now was moved by the game meanwhile.
           Above the main thread: the gate knew it when it was raised. */
        s32 now;
        if (R_SUCCEEDED(svcGetThreadPriority(&now, CUR_THREAD_HANDLE)) &&
            (now == ran_at - 1 ||
             (g_prio_own && now > 0 && now == g_o2n_gate.main_prio - 1))) {
            svcSetThreadPriority(CUR_THREAD_HANDLE, (u32)ran_at);
        }
        return;
    }
    if (given != ran_at) {
        prio_note_loan(tid, ran_at, given);
    }
    /* The game may give it another one while we write; the gate lists that one
       before the kernel hears of it, so a look after the write finds it. */
    int32_t written;
    int tries = LOWER_TRIES;
    do {
        written = given;
        svcSetThreadPriority(CUR_THREAD_HANDLE, (u32)written);
        given = prio_given(NULL);
    } while (given >= 0 && given != written && --tries);
}
