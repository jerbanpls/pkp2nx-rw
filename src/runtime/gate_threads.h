/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The game's threads as the gate knows them: their handles, and the priority
 * the game gave each. Included by gate.c alone, after libnx's svc.h, and by the
 * test (tests/caller_priority.c). Runs on the game's threads: atomics and raw
 * SVCs only.
 *
 * The kernel cannot be asked for that priority. What it answers includes what
 * it lends a thread that holds a mutex others wait for, and what gfx.c lends
 * one that waits for the service thread. So it is written down when the thread
 * is made and at each SetThreadPriority.
 *
 * Id and priority stand in one word: a reader never sees one thread's id with
 * another's priority, however fast a slot changes hands. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/gate.h"

#define GIVEN_PRIO_BITS 8
#define LOWEST_PRIO 63u /* the kernel refuses a higher number */

/* A slot is free while its handle is 0. A closed handle leaves at CloseHandle;
   one the kernel used again for something else fails the thread calls made
   with it. */
static struct {
    uint32_t handle;
    uint64_t given; /* thread id << GIVEN_PRIO_BITS | priority; 0: not known */
    bool worker;    /* the game lets it run on all its cores (gate_share3.h) */
} g_thread[O2N_GATE_MAX_THREADS];
static uint32_t g_threads_over; /* one did not fit: no reclaim can pause it */

/* Takes a free slot for the handle. NULL: there is none. */
static uint64_t *threads_take_slot(uint32_t handle)
{
    for (uint32_t i = 0; i < O2N_GATE_MAX_THREADS; i++) {
        uint32_t was = 0;
        if (__atomic_compare_exchange_n(&g_thread[i].handle, &was, handle, false, __ATOMIC_ACQ_REL,
                                        __ATOMIC_RELAXED)) {
            return &g_thread[i].given;
        }
    }
    return NULL;
}

/* A new thread, before it starts. */
static void threads_note(uint32_t handle)
{
    uint64_t *const word = threads_take_slot(handle);
    u64 id;
    s32 prio;
    if (!word) {
        __atomic_store_n(&g_threads_over, 1, __ATOMIC_RELEASE);
    } else if (R_SUCCEEDED(svcGetThreadId(&id, handle)) &&
               R_SUCCEEDED(svcGetThreadPriority(&prio, handle))) {
        __atomic_store_n(word, id << GIVEN_PRIO_BITS | (uint32_t)prio, __ATOMIC_RELEASE);
    }
}

static void threads_forget(uint32_t handle)
{
    /* 0 is no thread: it marks the free slots, one of which may be filled just now. */
    for (uint32_t i = 0; handle && i < O2N_GATE_MAX_THREADS; i++) {
        uint32_t was = __atomic_load_n(&g_thread[i].handle, __ATOMIC_ACQUIRE);
        if (was == handle) {
            __atomic_store_n(&g_thread[i].given, 0, __ATOMIC_RELEASE);
            __atomic_store_n(&g_thread[i].worker, false, __ATOMIC_RELEASE);
            /* Last, as it frees the slot. */
            __atomic_compare_exchange_n(&g_thread[i].handle, &was, 0, false, __ATOMIC_RELEASE,
                                        __ATOMIC_RELAXED);
        }
    }
}

/* The word of the thread with this id, and in *now what it holds. NULL: the
   gate does not know the thread. */
static uint64_t *threads_find(uint64_t id, uint64_t *now)
{
    for (uint32_t i = 0; id && i < O2N_GATE_MAX_THREADS; i++) {
        *now = __atomic_load_n(&g_thread[i].given, __ATOMIC_ACQUIRE);
        if (*now >> GIVEN_PRIO_BITS == id) {
            return &g_thread[i].given;
        }
    }
    return NULL;
}

/* -1: not known. */
static int32_t threads_given(uint64_t id)
{
    uint64_t now;
    return threads_find(id, &now) ? (int32_t)(now & LOWEST_PRIO) : -1;
}

/* The same for the calling thread, whose id goes to *tid (NULL: not wanted). */
static int32_t threads_given_self(uint64_t *tid)
{
    u64 self = 0;
    const bool named = R_SUCCEEDED(svcGetThreadId(&self, CUR_THREAD_HANDLE));
    if (tid) {
        *tid = named ? self : 0;
    }
    return named ? threads_given(self) : -1;
}

/* A new priority from the game, written down before the kernel is asked, and
   what is needed to undo that if the kernel says no. */
typedef struct {
    uint64_t *word; /* NULL: nothing was written */
    uint64_t before, after;
} GivenChange;

static GivenChange threads_give(uint64_t id, uint32_t prio)
{
    GivenChange c = {NULL, 0, id << GIVEN_PRIO_BITS | prio};
    uint64_t *const word = prio <= LOWEST_PRIO ? threads_find(id, &c.before) : NULL;
    /* Again if another thread sets the same one's, but not once it is gone. */
    while (word && !c.word && c.before >> GIVEN_PRIO_BITS == id) {
        if (__atomic_compare_exchange_n(word, &c.before, c.after, false, __ATOMIC_ACQ_REL,
                                        __ATOMIC_ACQUIRE)) {
            c.word = word;
        }
    }
    return c;
}

static void threads_undo(GivenChange *c)
{
    if (c->word) {
        __atomic_compare_exchange_n(c->word, &c->after, c->before, false, __ATOMIC_RELEASE,
                                    __ATOMIC_RELAXED);
    }
}
