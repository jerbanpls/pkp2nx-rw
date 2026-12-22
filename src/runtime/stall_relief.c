/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/*
 * Relief for starved game threads. On its own console the game has cores 3
 * and up for some of its threads; here they share cores 0 to 2, and Horizon
 * runs the highest priority on a core without ever slicing time. A thread that
 * spins for a lock can then keep the lock's holder, or a thread the holder
 * waits for, off its core for good.
 *
 * So while no frame comes, the threads that ran nearly all the time since the
 * last look are paused together for a moment, and the others get their cores.
 * A thread that really computes loses a tenth of its time, up to a third when
 * the frame lasts, and only in frames of RELIEF_FROM_MS or more.
 *
 * It has a thread of its own above the supervisor, whose rounds can take
 * seconds (a reclaim pass, a stall report).
 */

#include <switch.h>

#include "o2n/boot.h"
#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/log.h"
#include "o2n/reclaim.h"
#include "o2n/stall.h"
#include "stall_priv.h"

#define EVERY_MS 20u
#define EVERY_NS ((s64)(EVERY_MS * NS_PER_MS))
#define RELIEF_FROM_MS 80u
/* The first look only notes the CPU times, so it comes one step early. */
#define FIRST_LOOK_MS (RELIEF_FROM_MS - EVERY_MS)
/* The pause doubles every GROW_AFTER pauses of a frame: threads between the
   paused one and the waiting one in priority take their share first. */
#define PAUSE_MS 2u
#define PAUSE_MOST_MS 10u
#define GROW_AFTER 3u
#define MOST_LINES 8u

#define CPU_UNKNOWN UINT64_MAX

/* What the last look saw. */
static struct {
    uint32_t n;
    Handle handle[O2N_GATE_MAX_THREADS];
    uint64_t cpu[O2N_GATE_MAX_THREADS];
    u64 at; /* 0: no look in this frame yet */
} g_look;

static uint64_t g_pauses, g_frames;

/* The thread's CPU time at the last look. Threads keep their place in the
   gate's list as a rule. */
static uint64_t last_cpu(Handle h, uint32_t place)
{
    if (place < g_look.n && g_look.handle[place] == h) {
        return g_look.cpu[place];
    }
    for (uint32_t i = 0; i < g_look.n; i++) {
        if (g_look.handle[i] == h) {
            return g_look.cpu[i];
        }
    }
    return CPU_UNKNOWN;
}

/* Pauses those of the n threads that ran three quarters or more of the time
   since the last look. Returns how many. */
static uint32_t look(const Handle *h, uint32_t n, s64 pause_ns)
{
    static Handle hog[O2N_GATE_MAX_THREADS];
    static uint64_t cpu[O2N_GATE_MAX_THREADS];
    const u64 now = armGetSystemTick(), span = g_look.at ? now - g_look.at : 0;
    uint32_t hogs = 0, paused = 0;
    for (uint32_t i = 0; i < n; i++) {
        cpu[i] = thread_cpu(h[i], CPU_UNKNOWN);
        const uint64_t before = span && cpu[i] != CPU_UNKNOWN ? last_cpu(h[i], i) : CPU_UNKNOWN;
        if (before != CPU_UNKNOWN && (cpu[i] - before) * 4 >= span * 3) {
            hog[hogs++] = h[i];
        }
    }
    g_look.at = now;
    if (hogs) {
        o2n_pause_lock(); /* a memory reclaim pauses and resumes the same threads */
        for (uint32_t i = 0; i < hogs; i++) {
            if (R_SUCCEEDED(svcSetThreadActivity(hog[i], ThreadActivity_Paused))) {
                hog[paused++] = hog[i];
            }
        }
        svcSleepThread(pause_ns);
        for (uint32_t i = 0; i < paused; i++) {
            svcSetThreadActivity(hog[i], ThreadActivity_Runnable);
        }
        o2n_pause_unlock();
        /* What ran during the pause does not count at the next look. */
        for (uint32_t i = 0; i < n; i++) {
            cpu[i] = thread_cpu(h[i], CPU_UNKNOWN);
        }
        g_look.at = armGetSystemTick();
    }
    for (uint32_t i = 0; i < n; i++) {
        g_look.handle[i] = h[i];
        g_look.cpu[i] = cpu[i];
    }
    g_look.n = n;
    return paused;
}

/* ms into a frame that does not come; *run counts its pauses. */
static void relieve(uint64_t ms, uint32_t *run)
{
    static uint32_t lines;
    if (g_look.at && armTicksToNs(armGetSystemTick() - g_look.at) < (uint64_t)EVERY_NS) {
        return;
    }
    const uint32_t doubled = *run / GROW_AFTER;
    uint32_t pause_ms = doubled < 3 ? PAUSE_MS << doubled : PAUSE_MOST_MS;
    if (pause_ms > PAUSE_MOST_MS) {
        pause_ms = PAUSE_MOST_MS;
    }
    Handle h[O2N_GATE_MAX_THREADS];
    const uint32_t n = o2n_gate_threads(h, O2N_GATE_MAX_THREADS);
    const uint32_t paused = look(h, n, (s64)(pause_ms * NS_PER_MS));
    if (!paused) {
        return;
    }
    g_pauses++;
    if ((*run)++) {
        return; /* this frame is counted and told */
    }
    g_frames++;
    if (lines < MOST_LINES) {
        lines++;
        O2N_INFO("stall: no frame for %lu ms and %u game thread(s) kept their cores: paused for "
                 "%u ms after every %u from here on (up to %u ms while it lasts), so that the "
                 "threads below them run (frame %lu of the run that needed it)",
                 LU(ms), paused, PAUSE_MS, EVERY_MS, PAUSE_MOST_MS, LU(g_frames));
    }
}

static void relief_main(void *arg)
{
    (void)arg;
    uint32_t seen = 0, run = 0;
    u64 since = 0;
    while (__atomic_load_n(&g_o2n_stop.reason, __ATOMIC_ACQUIRE) == O2N_STOP_NONE) {
        svcSleepThread(EVERY_NS);
        if (!__atomic_load_n(&g_stall_armed, __ATOMIC_ACQUIRE)) {
            continue;
        }
        const uint32_t frame = __atomic_load_n(&g_o2n_gfx.frames, __ATOMIC_RELAXED);
        const u64 now = armGetSystemTick();
        if (!since || frame != seen || frame == g_stall_base) {
            seen = frame;
            since = now;
            run = 0;
            g_look.at = 0;
            continue;
        }
        const uint64_t ms = ticks_ms(now - since);
        if (ms >= FIRST_LOOK_MS) {
            relieve(ms, &run);
        }
    }
}

void o2n_stall_relief_start(int prio)
{
    static Thread thread;
    Result rc = threadCreate(&thread, relief_main, NULL, NULL, 0x4000, prio, -2);
    if (R_FAILED(rc)) { /* outside the title's priorities: the supervisor's own */
        prio += 2;
        rc = threadCreate(&thread, relief_main, NULL, NULL, 0x4000, prio, -2);
    }
    if (R_SUCCEEDED(rc)) {
        svcSetThreadCoreMask(thread.handle, -3, 0x7);
        rc = threadStart(&thread);
        o2n_gate_note_own_thread("relief", thread.handle);
    }
    if (R_FAILED(rc)) {
        O2N_ERR("stall: the starvation relief's thread did not start (0x%x); no relief", rc);
        return;
    }
    O2N_INFO("stall: starvation relief on its own thread at priority %d, cores 0x7", prio);
}

uint64_t o2n_stall_relief_pauses(void)
{
    return __atomic_load_n(&g_pauses, __ATOMIC_RELAXED);
}

void relief_final(void)
{
    if (g_pauses) {
        O2N_INFO("stall: starvation relief paused game threads %lu time(s) in %lu frame(s)",
                 LU(g_pauses), LU(g_frames));
    }
}

/* ---- Self-test ----
   Both on core 2: one thread spins for a flag, another a step lower in
   priority sets it. This thread is above both and ends the test in time. */

static uint32_t g_flag;

static bool flag_set(void)
{
    return __atomic_load_n(&g_flag, __ATOMIC_ACQUIRE) != 0;
}

static void test_spin(void *arg)
{
    (void)arg;
    while (!flag_set()) {
    }
}

static void test_set(void *arg)
{
    (void)arg;
    __atomic_store_n(&g_flag, 1, __ATOMIC_RELEASE);
}

void o2n_stall_relief_self_test(void)
{
    enum { CORE = 2, STACK = 0x4000, LOOKS = 50 };
    Thread spin, set;
    s32 prio = 0;
    __atomic_store_n(&g_flag, 0, __ATOMIC_RELEASE);
    if (R_FAILED(svcGetThreadPriority(&prio, CUR_THREAD_HANDLE)) || prio > 57 ||
        R_FAILED(threadCreate(&spin, test_spin, NULL, NULL, STACK, prio + 1, CORE))) {
        return;
    }
    if (R_FAILED(threadCreate(&set, test_set, NULL, NULL, STACK, prio + 2, CORE))) {
        threadClose(&spin);
        return;
    }
    threadStart(&spin);
    svcSleepThread((s64)NS_PER_MS);
    threadStart(&set);
    svcSleepThread((s64)(10 * NS_PER_MS));
    const bool starved = !flag_set();
    const u64 t0 = armGetSystemTick();
    uint32_t looks = 0, paused = 0;
    g_look.at = 0;
    g_look.n = 0;
    for (; !flag_set() && looks < LOOKS; looks++) {
        paused += look(&spin.handle, 1, (s64)(PAUSE_MS * NS_PER_MS));
        if (!flag_set()) {
            svcSleepThread(EVERY_NS);
        }
    }
    const bool ran = flag_set();
    const uint64_t ms = ticks_ms(armGetSystemTick() - t0);
    __atomic_store_n(&g_flag, 1, __ATOMIC_RELEASE);
    threadWaitForExit(&spin);
    threadWaitForExit(&set);
    threadClose(&spin);
    threadClose(&set);
    g_look.at = 0;
    g_look.n = 0;
    if (starved && ran && paused) {
        O2N_INFO("self-test: starvation relief: a thread below a spinning one on its core did "
                 "not run in 10 ms, and ran %lu ms after the looks began (%u looks, %u pauses)",
                 LU(ms), looks, paused);
    } else {
        O2N_ERR("self-test: starvation relief: %s (%u looks, %u pauses, %lu ms)",
                !starved ? "the thread below the spinning one ran without it"
                : ran    ? "the thread ran with no pause"
                         : "the thread did not run",
                looks, paused, LU(ms));
    }
}
