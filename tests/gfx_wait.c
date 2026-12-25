/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* How long a game thread waits for the graphics service thread: src/runtime/gfx.c
 * as it is, over a clock that jumps when the console sleeps. test_gfx_wait.py
 * builds and runs this. */

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

/* ---- the kernel, by libnx's names; a tick is a nanosecond ---- */

typedef uint32_t u32, Result;
typedef uint64_t u64;
typedef int32_t s32;
typedef int64_t s64;

#define CUR_THREAD_HANDLE 0xFFFF8000u
#define KERNELRESULT(name) 0xEA01u
#define MAKERESULT(module, code) 0x1u
#define R_SUCCEEDED(rc) ((rc) == 0)
#define R_FAILED(rc) ((rc) != 0)
enum { ArbitrationType_WaitIfEqual, SignalType_Signal };

__asm__(".macro yield\n.endm"); /* gfx.c spins with it */

static u64 k_now, k_step;       /* the clock, and what a look at it takes */
static u64 k_sleep_at, k_slept; /* once it is that late the console sleeps so long */
static u64 k_answer_after;      /* waited time until the service thread answers, 0: never */
static u64 k_waited;

static u64 armGetSystemTick(void)
{
    k_now += k_step;
    return k_now;
}
static u64 armNsToTicks(u64 ns) { return ns; }
static u64 armTicksToNs(u64 ticks) { return ticks; }
static Result svcSignalToAddress(void *at, int type, s32 value, s32 count)
{
    (void)at, (void)type, (void)value, (void)count;
    return 0;
}
static Result svcWaitForAddress(void *at, int type, s32 value, s64 timeout);
static Result svcGetThreadPriority(s32 *prio, u32 thread)
{
    (void)thread;
    *prio = 44;
    return 0;
}
static Result svcSetThreadPriority(u32 thread, u32 prio)
{
    (void)thread, (void)prio;
    return 0;
}
static Result svcGetThreadId(u64 *id, u32 thread)
{
    (void)thread;
    *id = 7;
    return 0;
}

#include "gfx.c"

/* The answer comes by waited time: the service thread sleeps with the console. */
static Result svcWaitForAddress(void *at, int type, s32 value, s64 timeout)
{
    (void)at, (void)type, (void)value;
    u64 waits = (u64)timeout;
    bool answers = false;
    if (k_answer_after && k_waited + waits >= k_answer_after) {
        waits = k_answer_after - k_waited;
        answers = true;
    }
    if (k_slept && k_now + waits >= k_sleep_at) {
        /* The wait is over the moment the console wakes, the answer is not there yet. */
        waits = k_sleep_at > k_now ? k_sleep_at - k_now : 0;
        answers = false;
        k_now += k_slept;
        k_slept = 0;
    }
    k_now += waits;
    k_waited += waits;
    if (answers)
        o2n_gfx_answered();
    return answers ? 0 : NO_ANSWER;
}

/* ---- the rest of the runtime ---- */

O2nGateConfig g_o2n_gate;
void o2n_log(int level, const char *fmt, ...) { (void)level, (void)fmt; }
int32_t o2n_gate_own_priority(uint64_t *tid) { (void)tid; return -1; }
bool o2n_nvn_post_busy(void) { return false; }

/* ---- the tests ---- */

#define MS 1000000ull
#define HOUR (3600ull * 1000 * MS)

static int wrong;

static void expect(const char *what, u64 got, u64 want)
{
    if (got != want) {
        wrong++;
        printf("%s: %llu, not %llu\n", what, (unsigned long long)got, (unsigned long long)want);
    }
}

static uint32_t call(uint32_t timeout_ms, u64 answer_after, u64 sleep_at, u64 slept)
{
    g_o2n_gfx.ready = true;
    k_now = 1000 * HOUR;
    k_step = 100;
    k_waited = 0;
    k_answer_after = answer_after;
    k_sleep_at = k_now + sleep_at;
    k_slept = slept;
    return o2n_gfx_call(O2N_GFX_OP_RUN, 0, 0, timeout_ms);
}

int main(void)
{
    expect("a plain answer", call(5000, 40 * MS, 0, 0), 0);
    expect("a slow answer", call(20000, 19000 * MS, 0, 0), 0);
    expect("asleep while it waits", call(20000, 40 * MS, 10 * MS, 12 * HOUR), 0);
    /* A sleep costs one slice at most. */
    expect("asleep near the end", call(5000, 4300 * MS, 3500 * MS, 12 * HOUR), 0);
    expect("nobody gave up", o2n_gfx_stuck(), false);
    /* Last, as the service thread counts as stuck from then on. */
    expect("no answer at all", call(5000, 0, 0, 0), NO_ANSWER);
    expect("given up", o2n_gfx_stuck(), true);
    expect("after the time that was set, in seconds", k_waited / (1000 * MS), 5);
    expect("no further call", call(5000, 40 * MS, 0, 0), NO_ANSWER);
    return wrong != 0;
}
