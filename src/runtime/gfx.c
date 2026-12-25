/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* How the game's threads reach the service thread (gfx_service.c): a mailbox
   for one request at a time, and a bell that wakes the service thread for
   that and for queued work. The functions of the SDK that lead here are in
   gfx_hooks.c. */

#include <switch/arm/counter.h>
#include <switch/kernel/svc.h>
#include <switch/result.h>
#include <switch/types.h>

#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/log.h"
#include "o2n/util.h"

#include "caller_prio.h"
#include "word_lock.h"

/* What a call answers when the service thread does not. */
enum {
    NO_ANSWER = KERNELRESULT(TimedOut), /* and what the kernel says when a wait is over */
    NOT_STARTED = MAKERESULT(Module_Libnx, LibnxError_NotInitialized)
};

#define NS_PER_MS 1000000ull
#define CALL_SPIN_NS 20000ull

/* What is asked for. */
typedef struct {
    uint32_t op;
    uint32_t number; /* one more than the request before it */
    uint64_t with[2];
} Request;

/* How far it is. */
enum {
    PHASE_IDLE,
    PHASE_ASKED,   /* the request is written */
    PHASE_ANSWERED /* and so is the answer */
};

/* A call as its thread sees it. */
typedef struct {
    uint32_t op, timeout_ms;
    int32_t ran_at;    /* for prio_lower */
    u64 asked, posted; /* ticks: when it came, and when it had the mailbox */
} Call;

O2nGfxRuntime g_o2n_gfx;

static bool g_stuck; /* a deadline passed; for the rest of the run */
/* The mailbox and the bell are written by both sides all the time, so each has
   a cache line of its own. */
static _Alignas(64) struct {
    uint32_t taken; /* by a caller for its whole call (word_lock.h) */
    uint32_t phase; /* the caller sleeps on it */
    uint32_t answer;
    Request request;
} g_box;
static _Alignas(64) uint32_t g_bell;

void o2n_gfx_set_caller_priority(bool own) {
    g_prio_own = own;
}

int32_t o2n_gfx_boost(void) {
    return prio_raise();
}

void o2n_gfx_unboost(int32_t prio) {
    prio_lower(prio);
}

static void wake_all(uint32_t *word) {
    svcSignalToAddress(word, SignalType_Signal, 0, -1);
}

bool o2n_gfx_stuck(void) {
    return __atomic_load_n(&g_stuck, __ATOMIC_ACQUIRE);
}

/* --- the bell ---------------------------------------------------------------- */

void o2n_gfx_kick(void) {
    __atomic_fetch_add(&g_bell, 1u, __ATOMIC_SEQ_CST);
    wake_all(&g_bell);
}

uint32_t o2n_gfx_bell(void) {
    return __atomic_load_n(&g_bell, __ATOMIC_SEQ_CST);
}

bool o2n_gfx_wait_bell(uint32_t seen, uint64_t timeout_ns) {
    /* The kernel looks at the count, too, so a ring in between is not lost. */
    const s64 at_most = timeout_ns == UINT64_MAX ? -1 : (s64)timeout_ns;
    return o2n_gfx_bell() != seen ||
           svcWaitForAddress(&g_bell, ArbitrationType_WaitIfEqual, (s32)seen, at_most) !=
               NO_ANSWER;
}

/* --- a call, on the caller's thread ------------------------------------------- */

/* False: the service thread hangs, and the one who has the mailbox will never
   let go of it. */
static bool mailbox_take(Call *c) {
    while (!o2n_gfx_stuck()) {
        if (word_lock_try(&g_box.taken))
            return true;
        if (c->ran_at == NOT_RAISED)
            c->ran_at = prio_raise();
        word_lock_sleep(&g_box.taken);
    }
    return false;
}

static void post(Call *c, uint64_t arg0, uint64_t arg1) {
    g_box.request =
        (Request){.op = c->op, .number = g_box.request.number + 1, .with = {arg0, arg1}};
    __atomic_store_n(&g_box.phase, PHASE_ASKED, __ATOMIC_RELEASE);
    o2n_gfx_kick();
    c->posted = armGetSystemTick();
}

/* A look at the request: false once it is answered, else the time of the look. */
static bool unanswered(uint32_t *state, u64 *now) {
    *state = __atomic_load_n(&g_box.phase, __ATOMIC_ACQUIRE);
    if (*state == PHASE_ANSWERED)
        return false;
    *now = armGetSystemTick();
    return true;
}

/* False: the deadline came first. Most answers come within microseconds, which
   is less than a sleep takes. */
static bool answered(Call *c) {
    const u64 deadline = c->posted + armNsToTicks(c->timeout_ms * NS_PER_MS);
    u64 spin_end = c->posted + armNsToTicks(CALL_SPIN_NS);
    if (spin_end > deadline)
        spin_end = deadline;

    uint32_t state;
    u64 now = 0;
    bool waiting;
    while ((waiting = unanswered(&state, &now)) && now < spin_end)
        __asm__ volatile("yield");

    /* Once, also when the kernel refuses. */
    if (waiting && now < deadline && c->ran_at == NOT_RAISED)
        c->ran_at = prio_raise();
    while (waiting && now < deadline) {
        svcWaitForAddress(&g_box.phase, ArbitrationType_WaitIfEqual, (s32)state,
                          (s64)armTicksToNs(deadline - now));
        waiting = unanswered(&state, &now);
    }
    return !waiting;
}

/* Nobody waits for the service thread again, and those asleep at the mailbox
   are let go. The mailbox stays taken: its answer may still come. */
static void give_up(const Call *c) {
    prio_lower(c->ran_at);
    __atomic_store_n(&g_stuck, true, __ATOMIC_RELEASE);
    wake_all(&g_box.taken);
    O2N_ERR("gfx: no answer to operation %u in %u ms, after %u presented frames; the service "
            "thread counts as stuck and gets no more calls",
            c->op, c->timeout_ms, __atomic_load_n(&g_o2n_gfx.frames, __ATOMIC_RELAXED));
}

/* The answer; the mailbox is free after it. */
static uint32_t collect(const Call *c) {
    /* A thread that goes back far down (own) does so without the mailbox. */
    const bool lower_last = g_prio_own;
    if (!lower_last)
        prio_lower(c->ran_at);
    const uint32_t answer = g_box.answer;
    __atomic_store_n(&g_box.phase, PHASE_IDLE, __ATOMIC_RELAXED);
    word_lock_drop(&g_box.taken);
    if (lower_last)
        prio_lower(c->ran_at);
    return answer;
}

static unsigned long ms_between(u64 from, u64 to) {
    return (unsigned long)(armTicksToNs(to - from) / NS_PER_MS);
}

/* A tenth of a second is a hitch that a player sees. The first ones are
   enough to find out who asks for so long. */
static bool worth_a_line(unsigned long call_ms) {
    enum { HITCH_MS = 100, LINES = 32 };
    static uint32_t hitches;
    return call_ms >= HITCH_MS && __atomic_fetch_add(&hitches, 1u, __ATOMIC_RELAXED) < LINES;
}

static void note_slow(const Call *c) {
    const u64 done = armGetSystemTick();
    const unsigned long all = ms_between(c->asked, done);
    if (!worth_a_line(all))
        return;
    u64 tid = 0;
    s32 prio = 0;
    svcGetThreadId(&tid, CUR_THREAD_HANDLE);
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    O2N_INFO("gfx: %lu ms for one service call: %lu ms until the mailbox was free and %lu ms until "
             "the answer (operation %u, thread %lu, priority %d%s)",
             all, ms_between(c->asked, c->posted), ms_between(c->posted, done), c->op,
             (unsigned long)tid, prio,
             c->ran_at == NOT_RAISED ? "" : ", raised one step while waiting");
}

uint32_t o2n_gfx_call(uint32_t op, uint64_t arg0, uint64_t arg1, uint32_t timeout_ms) {
    if (!__atomic_load_n(&g_o2n_gfx.ready, __ATOMIC_ACQUIRE))
        return NOT_STARTED;
    Call c = {.op = op, .timeout_ms = timeout_ms, .asked = armGetSystemTick()};
    c.ran_at = prio_raise_early();
    if (!mailbox_take(&c)) {
        prio_lower(c.ran_at);
        return NO_ANSWER;
    }
    post(&c, arg0, arg1);
    if (!answered(&c)) {
        give_up(&c);
        return NO_ANSWER;
    }
    const uint32_t answer = collect(&c);
    note_slow(&c);
    return answer;
}

uint32_t o2n_gfx_run(O2nGfxFn fn, void *ctx, uint32_t timeout_ms) {
    const uint64_t what = (uintptr_t)fn, with = (uintptr_t)ctx;
    return o2n_gfx_call(O2N_GFX_OP_RUN, what, with, timeout_ms);
}

bool o2n_gfx_busy(uint32_t *op) {
    *op = __atomic_load_n(&g_box.request.op, __ATOMIC_RELAXED);
    if (o2n_gfx_stuck() || __atomic_load_n(&g_box.taken, __ATOMIC_ACQUIRE))
        return true;
    return o2n_nvn_post_busy();
}

/* --- on the service thread ------------------------------------------------------ */

uint32_t o2n_gfx_peek(uint64_t arg[2], uint32_t *seq) {
    if (__atomic_load_n(&g_box.phase, __ATOMIC_ACQUIRE) != PHASE_ASKED)
        return O2N_GFX_OP_NONE;
    const Request asked = g_box.request;
    arg[0] = asked.with[0];
    arg[1] = asked.with[1];
    *seq = asked.number;
    return asked.op;
}

void o2n_gfx_serve_done(uint32_t result) {
    g_box.answer = result;
    __atomic_store_n(&g_box.phase, PHASE_ANSWERED, __ATOMIC_RELEASE);
    wake_all(&g_box.phase);
}
