/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <malloc.h>
#include <switch.h>

#include "o2n/boot.h"
#include "o2n/commit.h"
#include "o2n/gate.h"
#include "o2n/log.h"
#include "o2n/pinfault.h"
#include "o2n/zram.h"

#define PIN_REPEAT_MAX 500u
#define PIN_WAIT_NS    3000000000ull
#define PIN_REPORT_NS  1000000000ull
#define PIN_RETRY      0x7FFFFFFFu

extern uint64_t g_o2n_zstack_top;

O2nPinStat g_o2n_pin_stat;

/* The one fault at a time that is asked about: the kernel lets in no second one.
   The faulting thread writes it and then a new seq; a helper that gets `taken` up
   to seq has the job, and writes rc and then done = seq. */
static struct {
    uint64_t far;
    uint64_t pc;
    uint64_t lr;
    uint32_t esr;
    uint32_t report; /* 0: handle it; 1, 2: log why the game stops (give_up) */
    uint32_t seq, taken, done;
    uint32_t rc;
} g_req;

static Thread g_helpers[O2N_PIN_HELPERS];
static bool g_on; /* they run */
/* The last address handled and how often in a row it came back (o2n_pinned_fault). */
static uint64_t g_rep_far;
static uint32_t g_rep_run;

static uint32_t map_wait(O2nCommit *c, uint64_t chunk, uint64_t size) {
    uint32_t tries = 0;
    uint32_t rc;
    for (;;) {
        rc = c->map(chunk, size);
        if (!rc || !o2n_commit_rc_waits(rc) || tries >= O2N_COMMIT_OOM_TRIES)
            break;
        tries += o2n_commit_oom_wait(c);
    }
    if (rc) o2n_commit_note_fail(c, chunk, rc);
    return rc;
}

static uint32_t handle(uint64_t far, uint32_t esr) {
    O2nCommit *c = &g_o2n_commit;
    uint32_t dfsc = esr & 0x3Cu;
    if (dfsc == 0x0Cu) return PIN_RETRY;
    if (dfsc != 0x04u) return 1u;

    uint64_t idx = (far - c->base) >> c->shift;
    uint64_t size = 1ull << c->shift;
    uint64_t chunk = c->base + (idx << c->shift);
    uint64_t bit = 1ull << (idx % 64u);

    if (__atomic_load_n(&c->bitmap[idx / 64u], __ATOMIC_ACQUIRE) & bit) {
        uint32_t *zrec = __atomic_load_n(&c->zrec, __ATOMIC_ACQUIRE);
        uint32_t r = zrec ? __atomic_load_n(&zrec[idx], __ATOMIC_ACQUIRE) : 0u;
        if (r == O2N_ZREC_BUSY) return PIN_RETRY;
        if (r != 0u) {
            uint32_t zrc = o2n_zram_fault((uint32_t)idx);
            return (zrc == 1u) ? PIN_RETRY : zrc;
        }
        uint64_t *holes = c->holes;
        uint64_t hbit = holes ? (__atomic_load_n(&holes[idx / 64u], __ATOMIC_ACQUIRE) & bit) : 0ull;
        if (hbit) __atomic_fetch_and(&holes[idx / 64u], ~bit, __ATOMIC_ACQ_REL);
        uint32_t rc = map_wait(c, chunk, size);
        if (rc && hbit) __atomic_fetch_or(&holes[idx / 64u], bit, __ATOMIC_ACQ_REL);
        return rc ? rc : PIN_RETRY;
    }

    uint32_t rc = map_wait(c, chunk, size);
    if (!rc && o2n_commit_mark(c, idx))
        __atomic_fetch_add(&c->faults, 1u, __ATOMIC_RELAXED);
    return rc;
}

/* What a helper does for a request it has taken. */
static uint32_t serve(void) {
    if (!g_req.report) return handle(g_req.far, g_req.esr);
    O2N_ERR("lazy memory: a fault at 0x%lx (esr 0x%x, pc 0x%lx, lr 0x%lx) inside an SDK critical section was not handled (%s); the game stops",
            (unsigned long)g_req.far, g_req.esr,
            (unsigned long)g_req.pc, (unsigned long)g_req.lr,
            g_req.report == 1u ? "outside the lazy heap" : "the map failed");
    o2n_logfile_pump();
    return 0u;
}

static void helper_main(void *arg) {
    (void)arg;
    while (true) {
        const uint32_t s = __atomic_load_n(&g_req.seq, __ATOMIC_ACQUIRE);
        uint32_t t = __atomic_load_n(&g_req.taken, __ATOMIC_ACQUIRE);
        const bool mine = s != t &&
                          __atomic_compare_exchange_n(&g_req.taken, &t, s, false,
                                                      __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
        if (!mine) {
            svcSleepThread((s64)O2N_PIN_POLL_NS);
        } else {
            const uint32_t answer = serve();
            __atomic_store_n(&g_req.rc, answer, __ATOMIC_RELAXED);
            __atomic_store_n(&g_req.done, s, __ATOMIC_RELEASE);
        }
    }
}

/* On the faulting thread, which may be pinned to its core and so may not sleep.
   False: no helper answered in wait_ns. */
static bool ask(uint32_t report, uint64_t wait_ns, uint32_t *rc) {
    const uint64_t t0 = armGetSystemTick();
    const uint32_t last = g_req.seq, seq = last + 1u;
    g_req.report = report;
    __atomic_store_n(&g_req.seq, seq, __ATOMIC_RELEASE);
    while (__atomic_load_n(&g_req.done, __ATOMIC_ACQUIRE) != seq) {
        const uint64_t waited = armTicksToNs(armGetSystemTick() - t0);
        if (waited > wait_ns) {
            /* So that none takes it later, when it means nothing any more. */
            uint32_t untaken = last;
            __atomic_compare_exchange_n(&g_req.taken, &untaken, seq, false,
                                        __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
            return false;
        }
        __asm__ volatile("yield");
    }
    uint64_t ns = armTicksToNs(armGetSystemTick() - t0);
    if (!report && ns > g_o2n_pin_stat.longest_ns)
        g_o2n_pin_stat.longest_ns = ns;
    *rc = __atomic_load_n(&g_req.rc, __ATOMIC_RELAXED);
    return true;
}

static uint32_t give_up(uint32_t why) {
    if (__atomic_load_n(&g_on, __ATOMIC_ACQUIRE)) {
        uint32_t rc = 0u;
        ask(why, PIN_REPORT_NS, &rc);
    }
    return 1u;
}

uint32_t o2n_pinned_fault(const uint8_t *frame, uint32_t esr) {
    uint64_t far = *(const uint64_t *)(frame + 0x70);
    uint64_t pc = *(const uint64_t *)(frame + 0x58);
    uint64_t lr = *(const uint64_t *)(frame + 0x48);
    g_req.far = far;
    g_req.esr = esr;
    g_req.pc = pc;
    g_req.lr = lr;
    g_o2n_pin_stat.last_far = far;

    O2nCommit *c = &g_o2n_commit;
    if (!__atomic_load_n(&g_on, __ATOMIC_ACQUIRE) ||
        !__atomic_load_n(&c->enabled, __ATOMIC_ACQUIRE) ||
        !o2n_commit_inside(c, far)) {
        g_o2n_pin_stat.refused++;
        return give_up(1u);
    }

    if (far == g_rep_far) {
        g_rep_run++;
        if (g_rep_run > PIN_REPEAT_MAX) {
            g_o2n_pin_stat.gave_up++;
            return give_up(2u);
        }
    } else {
        g_rep_far = far;
        g_rep_run = 1u;
    }

    uint32_t rc = 1u;
    if (!ask(0u, PIN_WAIT_NS, &rc) || (rc != 0u && rc != PIN_RETRY)) {
        g_o2n_pin_stat.gave_up++;
        return give_up(2u);
    }
    if (rc == 0u) {
        g_rep_far = 0u;
        g_rep_run = 0u;
        g_o2n_pin_stat.faults++;
    }
    return 0u;
}

bool o2n_pin_start(void) {
    static const int k_cores[O2N_PIN_HELPERS] = { 0, 1, 3 };
    static const char *const k_names[O2N_PIN_HELPERS] = {
        "fault helper core 0",
        "fault helper core 1",
        "fault helper core 3",
    };

    if (!g_o2n_zstack_top) {
        void *stack = memalign(16u, 0x2000u);
        if (!stack) {
            O2N_ERR("lazy memory: no stack for critical-section faults; they end the game as before");
            return false;
        }
        g_o2n_zstack_top = (uint64_t)(uintptr_t)stack + 0x2000u;
    }

    for (int k = 0; k < O2N_PIN_HELPERS; k++) {
        Result rc = threadCreate(&g_helpers[k], helper_main, NULL, NULL, 0x2000u, 0x1c, k_cores[k]);
        if (R_SUCCEEDED(rc)) rc = threadStart(&g_helpers[k]);
        if (R_SUCCEEDED(rc)) {
            o2n_gate_note_own_thread(k_names[k], g_helpers[k].handle);
        } else {
            O2N_ERR("lazy memory: critical-section fault helper %d: 0x%x; such faults end the game as before",
                    k, rc);
            return false;
        }
    }

    __atomic_store_n(&g_on, true, __ATOMIC_RELEASE);
    O2N_INFO("lazy memory: faults inside SDK critical sections go to %d helper threads (cores 0, 1 and 3, polled every %llu ms)",
             O2N_PIN_HELPERS, (unsigned long long)(O2N_PIN_POLL_NS / 1000000ull));
    return true;
}
