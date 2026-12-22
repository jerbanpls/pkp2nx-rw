/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Waiting for memory: what a thread does when the kernel has none for its
   chunk, and what a give-back does for it. The exception entry has its own
   copy of the wait (oom_wait in commit_asm.s), on the same words of O2nCommit:

     oom_waits  counts the waits: a thread adds itself
     oom_want   set, and signalled, to ask the supervisor for a reclaim pass
     oom_gen    what the threads sleep on; a give-back moves it

   Runs on game threads: no C library. */

#include <switch.h>

#include "o2n/commit.h"

uint8_t g_o2n_oom_wake; /* memory_wait_wake: signals are sent; commit_asm.s reads the byte */
uint32_t g_o2n_oom_gen_seen; /* commit_asm.s: oom_gen before its signal, one thread at a time */
uint64_t g_o2n_oom_woken;
static uint64_t g_waits_signalled; /* oom_waits at the last signal */

void o2n_commit_set_oom_wake(bool on)
{
    g_o2n_oom_wake = on;
}

bool o2n_commit_oom_wake(void)
{
    return g_o2n_oom_wake;
}

/* True: the wait counts as a try. Not when a give-back ended it, or came
   before it. Any other result does, also that of a thread that has to end, so
   that nothing loops without waiting. */
bool o2n_commit_oom_wait(O2nCommit *c)
{
    const uint32_t gen = __atomic_load_n(&c->oom_gen, __ATOMIC_ACQUIRE);
    __atomic_store_n(&c->oom_want, 1, __ATOMIC_RELEASE);
    __atomic_add_fetch(&c->oom_waits, 1, __ATOMIC_SEQ_CST);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (g_o2n_oom_wake) {
        svcSignalToAddress(&c->oom_want, SignalType_Signal, 0, 1);
    }
    const Result rc = svcWaitForAddress(&c->oom_gen, ArbitrationType_WaitIfEqual, (s32)gen,
                                        (s64)O2N_COMMIT_OOM_WAIT_NS);
    const bool freed = rc == 0 || rc == O2N_COMMIT_RC_ARB_CHANGED;
    if (freed) {
        __atomic_add_fetch(&g_o2n_oom_woken, 1, __ATOMIC_RELAXED);
    }
    return !freed;
}

/* Memory was given back. The SVC is spared while nobody waits: a thread counts
   itself, and either reads oom_gen after that or sleeps only if it has not
   moved. So with no new count since the last signal, none sleeps on an old
   oom_gen. */
void o2n_commit_oom_freed(O2nCommit *c)
{
    if (!g_o2n_oom_wake) {
        return;
    }
    __atomic_add_fetch(&c->oom_gen, 1, __ATOMIC_SEQ_CST);
    const uint64_t waits = __atomic_load_n(&c->oom_waits, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&g_waits_signalled, __ATOMIC_RELAXED) != waits) {
        __atomic_store_n(&g_waits_signalled, waits, __ATOMIC_RELAXED);
        svcSignalToAddress(&c->oom_gen, SignalType_Signal, 0, -1);
    }
}
