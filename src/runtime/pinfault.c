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
#define PIN_STACK      0x2000u

extern uint64_t g_o2n_zstack_top;

/* The faulting thread counts here, one at a time; commit_status.c logs it. */
/* How often a waiting thread is looked for, and the number of helpers. */
enum { POLL_NS = 2000000, HELPERS = 3 };

static O2nPinStat g_stat;

/* The one fault at a time that is asked about: the kernel lets in no second one. */
static struct {
    uint64_t far, pc, lr;
    uint32_t esr;
} g_fault;

/* What a helper is asked to do: to handle the fault, or to log why the game stops. */
typedef enum { HANDLE, LOG_NOT_OURS, LOG_FAILED } Task;

/* How it is handed over. The faulting thread writes the fault, the task and then
   a new seq; a helper that gets `taken` up to seq has the job, and writes rc and
   then done = seq. */
static struct {
    bool open; /* the helpers run */
    Task task;
    uint32_t seq, taken, done, rc;
} g_job;

/* The last address handled and how often in a row it came back. */
static struct {
    uint64_t far;
    uint32_t run;
} g_repeat;

/* Maps a chunk; without memory for it, waits for a reclaim pass a number of times. */
static uint32_t map_wait(O2nCommit *c, uint64_t chunk) {
    const uint64_t size = 1ull << c->shift;
    uint32_t rc = c->map(chunk, size);
    for (uint32_t waited = 0u; waited < O2N_COMMIT_OOM_TRIES && o2n_commit_rc_waits(rc);
         rc = c->map(chunk, size))
        waited += o2n_commit_oom_wait() ? 1u : 0u;
    if (rc != 0u) /* still, or it failed for another reason */
        o2n_commit_note_fail(c, (O2nCommitTry){chunk, rc});
    return rc;
}

/* A fault on a chunk that counts as mapped: it is packed or on probation, or it
   lost pages, or another thread has just mapped it (then the access works now). */
static uint32_t handle_mapped(O2nCommit *c, uint64_t idx, uint64_t chunk) {
    const uint32_t *recs = __atomic_load_n(&c->zrec, __ATOMIC_ACQUIRE);
    const uint32_t rec = recs != NULL ? __atomic_load_n(&recs[idx], __ATOMIC_ACQUIRE) : 0u;
    if (rec == O2N_ZREC_BUSY)
        return PIN_RETRY;
    if (rec != 0u) {
        const uint32_t back = o2n_zram_fault((uint32_t)idx);
        return back == 1u ? PIN_RETRY : back; /* 1: busy by now */
    }

    /* The hole's bit goes first: what loses pages again after that sets it anew. */
    const uint64_t bit = 1ull << (idx % 64u);
    uint64_t *word = c->holes != NULL ? &c->holes[idx / 64u] : NULL;
    const bool hole = word != NULL && (__atomic_load_n(word, __ATOMIC_ACQUIRE) & bit) != 0u;
    if (hole)
        __atomic_fetch_and(word, ~bit, __ATOMIC_ACQ_REL);
    const uint32_t rc = map_wait(c, chunk);
    if (rc != 0u && hole)
        __atomic_fetch_or(word, bit, __ATOMIC_ACQ_REL);
    return rc != 0u ? rc : PIN_RETRY;
}

/* 0: the chunk was mapped. PIN_RETRY: the access may work now. Else a failure. */
static uint32_t handle(uint64_t far, uint32_t esr) {
    switch (esr & 0x3Cu) { /* the kind of fault, without the table level */
    case 0x04u: /* nothing is mapped there */
        break;
    case 0x0Cu: /* no rights: it is being shown or hidden just now */
        return PIN_RETRY;
    default:
        return 1u;
    }

    O2nCommit *c = &g_o2n_commit;
    const uint64_t idx = (far - c->base) >> c->shift, chunk = c->base + (idx << c->shift);
    const uint64_t mapped = __atomic_load_n(&c->bitmap[idx / 64u], __ATOMIC_ACQUIRE);
    if ((mapped >> (idx % 64u) & 1u) != 0u)
        return handle_mapped(c, idx, chunk);
    const uint32_t rc = map_wait(c, chunk);
    if (rc == 0u && o2n_commit_mark(c, idx))
        __atomic_fetch_add(&c->faults, 1u, __ATOMIC_RELAXED);
    return rc;
}

static void log_end(const char *why) {
    O2N_ERR("lazy memory: a fault at 0x%lx (esr 0x%x, pc 0x%lx, lr 0x%lx) inside an SDK critical section was not handled (%s); the game stops",
            (unsigned long)g_fault.far, g_fault.esr, (unsigned long)g_fault.pc,
            (unsigned long)g_fault.lr, why);
    o2n_logfile_pump();
}

/* What was asked, by a helper that has taken the job. */
static uint32_t serve(void) {
    switch (g_job.task) {
    case HANDLE:
        return handle(g_fault.far, g_fault.esr);
    case LOG_NOT_OURS:
        log_end("outside the lazy heap");
        break;
    default:
        log_end("the map failed");
        break;
    }
    return 0u;
}

/* Waits until this helper gets a job, and answers its number. It looks every
   POLL_NS, as the faulting thread cannot wake it. */
static uint32_t next_job(void) {
    for (;; svcSleepThread(POLL_NS)) {
        const uint32_t seq = __atomic_load_n(&g_job.seq, __ATOMIC_ACQUIRE);
        uint32_t taken = __atomic_load_n(&g_job.taken, __ATOMIC_ACQUIRE);
        /* Refused: another helper was faster. */
        if (taken != seq && __atomic_compare_exchange_n(&g_job.taken, &taken, seq, false,
                                                        __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            return seq;
    }
}

static void helper_main(void *arg) {
    (void)arg;
    for (;;) {
        const uint32_t mine = next_job();
        __atomic_store_n(&g_job.rc, serve(), __ATOMIC_RELAXED);
        __atomic_store_n(&g_job.done, mine, __ATOMIC_RELEASE);
    }
}

typedef struct {
    bool came;
    uint32_t rc;
    uint64_t ns; /* it took */
} Answer;

/* Has a helper do `task` with g_fault, and waits for it up to most_ns: without an
   SVC, as this is the faulting thread, which may be pinned to its core. */
static Answer ask(Task task, uint64_t most_ns) {
    const uint64_t from = armGetSystemTick();
    uint32_t before = g_job.seq;
    const uint32_t mine = before + 1u;
    g_job.task = task;
    __atomic_store_n(&g_job.seq, mine, __ATOMIC_RELEASE); /* all else is written by now */
    Answer a = {0};
    for (;;) {
        /* The clock is read last: an answer that came just in time counts. */
        a.came = __atomic_load_n(&g_job.done, __ATOMIC_ACQUIRE) == mine;
        a.ns = armTicksToNs(armGetSystemTick() - from);
        if (a.came || a.ns > most_ns)
            break;
        __asm__ volatile("yield");
    }
    if (a.came)
        a.rc = __atomic_load_n(&g_job.rc, __ATOMIC_RELAXED);
    else /* no helper is to take it later, when it means nothing any more */
        __atomic_compare_exchange_n(&g_job.taken, &before, mine, false, __ATOMIC_ACQ_REL,
                                    __ATOMIC_ACQUIRE);
    return a;
}

/* The game stops: first a helper logs why, as this thread may not. */
static uint32_t give_up(uint64_t *counter, Task log) {
    ++*counter;
    if (__atomic_load_n(&g_job.open, __ATOMIC_ACQUIRE))
        (void)ask(log, PIN_REPORT_NS);
    return 1u;
}

/* Whether the same access faulted again and again without getting anywhere. */
static bool stuck_at(uint64_t far) {
    if (g_repeat.far != far) {
        g_repeat.far = far;
        g_repeat.run = 0u;
    }
    return ++g_repeat.run > PIN_REPEAT_MAX;
}

/* A register that the kernel's exception entry saved. */
static uint64_t saved(const uint8_t *frame, uint32_t at) {
    return *(const uint64_t *)(frame + at);
}

O2nPinStat o2n_pin_stat(void)
{
    return g_stat;
}

uint32_t o2n_pinned_fault(const uint8_t *frame, uint32_t esr) {
    const uint64_t far = saved(frame, 0x70u);
    g_stat.last_far = far;
    g_fault.far = far;
    g_fault.esr = esr;
    g_fault.pc = saved(frame, 0x58u);
    g_fault.lr = saved(frame, 0x48u);

    const O2nCommit *c = &g_o2n_commit;
    const bool ours = __atomic_load_n(&g_job.open, __ATOMIC_ACQUIRE) &&
                      __atomic_load_n(&c->enabled, __ATOMIC_ACQUIRE) &&
                      o2n_commit_inside(c, far);
    if (!ours)
        return give_up(&g_stat.refused, LOG_NOT_OURS);

    Answer a = {0};
    if (!stuck_at(far))
        a = ask(HANDLE, PIN_WAIT_NS);
    if (a.came && a.ns > g_stat.longest_ns)
        g_stat.longest_ns = a.ns;
    if (!a.came || (a.rc != 0u && a.rc != PIN_RETRY))
        return give_up(&g_stat.gave_up, LOG_FAILED);
    if (a.rc == 0u) {
        g_stat.faults++;
        g_repeat.far = 0u;
        g_repeat.run = 0u;
    }
    return 0u;
}

/* The stack that the exception entry calls C on; RAM compression may have made it. */
static bool entry_stack(void) {
    if (g_o2n_zstack_top == 0u) {
        uint8_t *stack = memalign(16u, PIN_STACK);
        if (stack != NULL)
            g_o2n_zstack_top = (uint64_t)(uintptr_t)(stack + PIN_STACK);
    }
    return g_o2n_zstack_top != 0u;
}

bool o2n_pin_start(void) {
    /* One on each core that the game's threads run on: a helper on the core of
       the faulting thread cannot run while that one spins. */
    static struct {
        const char *name;
        int core;
        Thread thread;
    } helpers[HELPERS] = {
        {.name = "fault helper core 0", .core = 0},
        {.name = "fault helper core 1", .core = 1},
        {.name = "fault helper core 3", .core = 3},
    };

    if (!entry_stack()) {
        O2N_ERR("lazy memory: no stack for critical-section faults; they end the game as before");
        return false;
    }
    for (unsigned k = 0u; k < HELPERS; k++) {
        Thread *t = &helpers[k].thread;
        Result rc = threadCreate(t, helper_main, NULL, NULL, PIN_STACK, 0x1c, helpers[k].core);
        if (rc == 0u)
            rc = threadStart(t);
        if (rc != 0u) {
            O2N_ERR("lazy memory: critical-section fault helper %u: 0x%x; such faults end the game as before",
                    k, rc);
            return false;
        }
        o2n_gate_note_own_thread(helpers[k].name, t->handle);
    }

    __atomic_store_n(&g_job.open, true, __ATOMIC_RELEASE); /* now that all of them run */
    O2N_INFO("lazy memory: faults inside SDK critical sections go to %d helper threads (cores 0, 1 and 3, polled every %llu ms)",
             HELPERS, (unsigned long long)(POLL_NS / 1000000));
    return true;
}
