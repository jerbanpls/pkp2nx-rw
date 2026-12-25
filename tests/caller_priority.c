/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The priority of a game thread around its wait for the graphics service thread:
 * src/runtime/caller_prio.h over src/runtime/gate_threads.h, both as they are.
 * Below them stands a small kernel that knows what Horizon does with
 * priorities. test_caller_priority.py builds and runs this. */

#include <inttypes.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* ---- the kernel, by libnx's names ---- */

typedef uint32_t u32, Result;
typedef uint64_t u64;
typedef int32_t s32;

static const u32 CUR_THREAD_HANDLE = 0xFFFF8000; /* the calling thread, whichever it is */

static inline bool R_SUCCEEDED(Result rc)
{
    return rc == 0;
}

static inline bool R_FAILED(Result rc)
{
    return !R_SUCCEEDED(rc);
}

enum { NO_LOAN = 64, REFUSED = 0xE001, THREADS = 140 };

/* Thread n has the handle 0x100 + n and the id 2000 + n. */
static struct {
    int set;  /* svcSetThreadPriority's last */
    int loan; /* of the most important thread that waits for a mutex this one holds */
} k_thread[THREADS];
static int k_current;
static bool k_refuse;            /* SetThreadPriority fails */
static void (*k_after_set)(void); /* once: another thread runs right after it */

static int thread_of(u32 handle)
{
    return handle == CUR_THREAD_HANDLE ? k_current : (int)handle - 0x100;
}

static Result svcGetThreadId(u64 *id, u32 handle)
{
    const int n = thread_of(handle);
    if (n < 0 || n >= THREADS) {
        return REFUSED;
    }
    *id = 2000u + (u64)n;
    return 0;
}

static Result svcGetThreadPriority(s32 *prio, u32 handle)
{
    const int n = thread_of(handle);
    if (n < 0 || n >= THREADS) {
        return REFUSED;
    }
    *prio = k_thread[n].loan < k_thread[n].set ? k_thread[n].loan : k_thread[n].set;
    return 0;
}

static Result svcSetThreadPriority(u32 handle, u32 prio)
{
    if (k_refuse || prio > 63) {
        return REFUSED;
    }
    k_thread[thread_of(handle)].set = (int)prio;
    void (*const then)(void) = k_after_set;
    k_after_set = NULL;
    if (then) {
        then();
    }
    return 0;
}

#include "gate_threads.h"
#include "caller_prio.h"

/* ---- the rest of the runtime ---- */

O2nGateConfig g_o2n_gate;
static int log_lines;

void o2n_log(int level, const char *fmt, ...)
{
    char text[O2N_LOG_LINE_MAX];
    va_list args;
    va_start(args, fmt);
    vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    log_lines += level == O2N_LOG_INFO;
}

int32_t o2n_gate_own_priority(uint64_t *tid)
{
    return threads_given_self(tid);
}

/* ---- helpers ---- */

static int wrong;

static void expect(const char *what, long got, long want)
{
    if (got != want) {
        wrong++;
        printf("%s: %ld, not %ld\n", what, got, want);
    }
}

/* One thread, alone in the gate's list or not in it, becomes the caller. */
static void start(int prio, bool listed)
{
    memset(g_thread, 0, sizeof(g_thread));
    k_current = 7;
    k_thread[7].set = prio;
    k_thread[7].loan = NO_LOAN;
    if (listed) {
        threads_note(0x107);
    }
}

/* A call of the service thread, as o2n_gfx_call makes it when it has to sleep.
   The loans: at its begin, and from the moment it is raised. Returns what it
   slept at. */
static int wait_once(int loan_before, int loan_then)
{
    k_thread[k_current].loan = loan_before;
    int32_t ran_at = prio_raise_early();
    if (ran_at == NOT_RAISED) {
        ran_at = prio_raise();
    }
    k_thread[k_current].loan = loan_then;
    s32 slept_at = -1;
    svcGetThreadPriority(&slept_at, CUR_THREAD_HANDLE);
    prio_lower(ran_at);
    k_thread[k_current].loan = NO_LOAN;
    return slept_at;
}

/* The game's SetThreadPriority, as gate.c passes it on. */
static void game_gives(uint32_t prio)
{
    GivenChange c = threads_give(2007, prio);
    if (R_FAILED(svcSetThreadPriority(0x107, prio))) {
        threads_undo(&c);
    }
}

static void game_gives_50(void)
{
    game_gives(50);
}

/* ---- the tests; the game's main thread is at 44 ---- */

static void single_waits(void)
{
    static const struct {
        const char *what;
        bool own, listed;
        int prio, loan_before, loan_then;
        int slept_at, left_at;
    } cases[] = {
        {"current, no loan", false, true, 56, NO_LOAN, NO_LOAN, 55, 56},
        {"current, loan before", false, true, 56, 45, 45, 44, 45}, /* the fault own is for */
        {"current, loan while asleep", false, true, 56, NO_LOAN, 45, 45, 55},
        {"own, no loan", true, true, 56, NO_LOAN, NO_LOAN, 43, 56},
        {"own, loan before", true, true, 56, 45, 45, 43, 56},
        {"own, loan while asleep", true, true, 56, NO_LOAN, 45, 43, 56},
        {"own, higher loan while asleep", true, true, 56, NO_LOAN, 20, 20, 56},
        {"own, main thread", true, true, 44, NO_LOAN, NO_LOAN, 43, 44},
        {"own, presenting thread, loan", true, true, 45, 44, 44, 43, 45},
        {"own, above the main thread", true, true, 30, NO_LOAN, NO_LOAN, 29, 30},
        {"own, at the top", true, true, 0, NO_LOAN, NO_LOAN, 0, 0},
        {"own, not listed", true, false, 56, NO_LOAN, NO_LOAN, 55, 56},
        {"own, not listed, high", true, false, 24, NO_LOAN, NO_LOAN, 23, 24},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        g_prio_own = cases[i].own;
        start(cases[i].prio, cases[i].listed);
        expect(cases[i].what, wait_once(cases[i].loan_before, cases[i].loan_then),
               cases[i].slept_at);
        expect(cases[i].what, k_thread[7].set, cases[i].left_at);
    }
}

/* Only a thread that is two below the main one or lower is raised early, and
   only with own. */
static void early(void)
{
    for (int own = 0; own < 2; own++) {
        for (int prio = 1; prio < 64; prio++) {
            g_prio_own = own;
            start(prio, true);
            expect("raised early", prio_raise_early(), own && prio >= 46 ? prio : NOT_RAISED);
            expect("raised early to", k_thread[7].set, own && prio >= 46 ? 43 : prio);
        }
    }
}

static void meanwhile(void)
{
    g_prio_own = true;
    start(56, true);
    int32_t ran_at = prio_raise();
    game_gives(50);
    prio_lower(ran_at);
    expect("the game gave 50 during the wait", k_thread[7].set, 50);

    start(56, true);
    ran_at = prio_raise();
    k_after_set = game_gives_50;
    prio_lower(ran_at);
    expect("the game gave 50 while it was lowered", k_thread[7].set, 50);

    start(56, true);
    ran_at = prio_raise();
    threads_forget(0x107);
    prio_lower(ran_at);
    expect("its handle was closed during the wait", k_thread[7].set, 56);

    start(56, false);
    ran_at = prio_raise();
    k_thread[7].set = 12;
    prio_lower(ran_at);
    expect("not listed and moved during the wait", k_thread[7].set, 12);

    start(56, true);
    k_refuse = true;
    ran_at = prio_raise();
    k_refuse = false;
    expect("the kernel refused to raise it", ran_at, NOT_RAISED);
    prio_lower(ran_at);
    expect("nothing to lower", k_thread[7].set, 56);
}

/* 1 to 4, 8, 16 ... of the waits that begin on a loan leave a line. */
static void lines(void)
{
    g_prio_own = true;
    start(56, true);
    int before = log_lines;
    wait_once(NO_LOAN, 45);
    expect("lines without a loan at the begin", log_lines - before, 0);
    /* The waits so far count too, so go on to a full doubling. */
    for (int i = 0; i < 200; i++) {
        wait_once(45, 45);
    }
    before = log_lines;
    for (int i = 0; i < 2048; i++) {
        wait_once(45, 45);
    }
    expect("lines for 2048 loans", log_lines - before >= 3 && log_lines - before <= 4, 1);
}

static void list(void)
{
    start(56, true);
    expect("listed", threads_given(2007), 56);
    expect("not listed", threads_given(2008), -1);
    expect("id 0", threads_given(0), -1);
    game_gives(64);
    expect("a priority there is not", threads_given(2007), 56);
    k_refuse = true;
    game_gives(20);
    k_refuse = false;
    expect("refused by the kernel", threads_given(2007), 56);
    threads_forget(0);
    expect("no handle", threads_given(2007), 56);
    threads_forget(0x107);
    expect("closed", threads_given(2007), -1);
    GivenChange none = threads_give(2007, 50);
    threads_undo(&none);
    expect("given when closed", threads_given(2007), -1);

    for (int n = 0; n < O2N_GATE_MAX_THREADS; n++) {
        k_thread[n].set = n % 64;
        k_thread[n].loan = NO_LOAN;
        threads_note(0x100u + (uint32_t)n);
    }
    expect("room for all", (long)g_threads_over, 0);
    threads_note(0x100 + O2N_GATE_MAX_THREADS);
    expect("one too many", (long)g_threads_over, 1);
    for (int n = 0; n < O2N_GATE_MAX_THREADS; n++) {
        expect("each its own", threads_given(2000u + (uint64_t)n), n % 64);
    }
}

/* 1 to 63 and repeatable. 0, the top, cannot be raised. */
static int roll(void)
{
    static uint32_t dice = 0x9E3779B9u;
    dice ^= dice << 13;
    dice ^= dice >> 17;
    dice ^= dice << 5;
    return 1 + (int)((dice >> 8) % 63);
}

/* With own, no history of loans moves a thread for good. */
static void any_history(void)
{
    g_prio_own = true;
    for (int round = 0; round < 50000; round++) {
        const int given = 44 + roll() % 20;
        start(given, true);
        for (int wait = 0; wait < 2; wait++) {
            const int before = roll(), then = roll();
            expect("asleep above the main thread", wait_once(before, then) <= 43, 1);
            expect("back at its own", k_thread[7].set, given);
        }
    }
}

int main(void)
{
    g_o2n_gate.main_prio = 44;
    single_waits();
    early();
    meanwhile();
    lines();
    list();
    any_history();
    printf("caller priority: %d wrong\n", wrong);
    return wrong != 0;
}
