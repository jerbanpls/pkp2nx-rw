/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Before any code of the game: a small function with the instructions that a
   Switch 1 lacks goes the way the game's modules go (rewritten, mapped as
   code, its SVCs through the gate), and its results are checked. */

#include <switch.h>

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "o2n/boot.h"
#include "o2n/config.h"
#include "o2n/gate.h"
#include "o2n/loader.h"
#include "o2n/log.h"
#include "o2n/rewrite.h"
#include "o2n/util.h"

#define LU(x) ((unsigned long)(x))
#define PAGE 0x1000
#define BYTES (2 * PAGE) /* a page of code, and one for the patch area */

/* What it leaves in the memory at x0, by word. */
enum {
    CELL, LDADD_OLD, CAS_OLD, LDAPR, COUNTER, GATE_RC, GATE_VALUE, KERNEL_RC, KERNEL_VALUE, WORDS
};

static const uint32_t k_code[] = {
    0xD503237F, /* pacibsp                                            */
    0xA9BF7BFD, /* stp x29, x30, [sp, #-16]!                          */
    0xD28000A2, /* mov x2, #5                                         */
    0xF8E20003, /* ldaddal x2, x3, [x0]      CELL 10 -> 15            */
    0xF9000403, /* str x3, [x0, #8]          LDADD_OLD 10             */
    0xD28001E4, /* mov x4, #15                                        */
    0xD2800545, /* mov x5, #42                                        */
    0xC8E4FC05, /* casal x4, x5, [x0]        CELL 15 -> 42            */
    0xF9000804, /* str x4, [x0, #16]         CAS_OLD 15               */
    0xF8BFC006, /* ldapr x6, [x0]                                     */
    0xF9000C06, /* str x6, [x0, #24]         LDAPR 42                 */
    0xD53BE027, /* mrs x7, cntpct_el0        in 31.25 MHz ticks       */
    0xF9001007, /* str x7, [x0, #32]         COUNTER                  */
    0xAA0003E9, /* mov x9, x0                                         */
    0x52800421, /* mov w1, #33               GetInfo 33: the gate's   */
    0x52800002, /* mov w2, #0                                         */
    0xD2800003, /* mov x3, #0                                         */
    0xD4000521, /* svc #0x29                                          */
    0xA9028520, /* stp x0, x1, [x9, #40]     GATE_RC, GATE_VALUE      */
    0x52800001, /* mov w1, #0                CoreMask: the kernel's   */
    0x52900022, /* mov w2, #0x8001                                    */
    0x72BFFFE2, /* movk w2, #0xffff, lsl 16                           */
    0xD2800003, /* mov x3, #0                                         */
    0xD4000521, /* svc #0x29                                          */
    0xA9038520, /* stp x0, x1, [x9, #56]     KERNEL_RC, KERNEL_VALUE  */
    0xA8C17BFD, /* ldp x29, x30, [sp], #16                            */
    0xD65F0FFF, /* retab                                              */
};

typedef struct {
    char *err;
    size_t errsz;
    Handle self;
    uint64_t src, dst;
    bool heap, mapped; /* to undo */
    uint64_t word[WORDS + 3];
} Test;

static bool test_fail(const Test *t, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static bool test_fail(const Test *t, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(t->err, t->errsz, fmt, ap);
    va_end(ap);
    return false;
}

static bool load(Test *t)
{
    Result rc;
    t->self = o2n_loader_self(&rc);
    if (!t->self) {
        return test_fail(t, "own process handle: 0x%x", rc);
    }
    O2N_INFO("selftest: own process handle ok");
    rc = o2n_heap_set_extra(O2N_HEAP_ALIGN, &t->src);
    if (R_FAILED(rc)) {
        return test_fail(t, "heap extend: 0x%x", rc);
    }
    t->heap = true;
    memset((void *)(uintptr_t)t->src, 0, BYTES);
    memcpy((void *)(uintptr_t)t->src, k_code, sizeof(k_code));
    return true;
}

static bool map(Test *t)
{
    const O2nRewriteOptions opt = {.scale_ticks = true,
                                   .gate_entry = (uint64_t)(uintptr_t)&o2n_svc_trampoline};
    O2nRewriteStats st;
    O2nRewriteTarget to = {.text = (uint32_t *)(uintptr_t)t->src,
                           .text_words = O2N_ARRAY_SIZE(k_code),
                           .patch = (uint32_t *)(uintptr_t)(t->src + PAGE),
                           .patch_cap = PAGE / 4};
    char why[160] = "";
    bool rewritten = false;
    Result rc = 0;
    virtmemLock();
    t->dst = (uint64_t)(uintptr_t)virtmemFindCodeMemory(BYTES, PAGE);
    if (t->dst) {
        to.text_addr = t->dst;
        to.patch_addr = t->dst + PAGE;
        rewritten = o2n_rewrite_apply(&to, &opt, &st, why, sizeof(why)) == 0;
    }
    if (rewritten) {
        rc = svcMapProcessCodeMemory(t->self, t->dst, t->src, BYTES);
    }
    virtmemUnlock();
    if (!t->dst) {
        return test_fail(t, "no free code region");
    }
    if (!rewritten) {
        return test_fail(t, "rewrite: %s", why);
    }
    O2N_INFO("selftest: rewrote ret_pac %u lse %u rcpc %u svc %u tick %u (%zu patch words)",
             st.sites[O2N_SITE_RET_PAC], st.sites[O2N_SITE_LSE], st.sites[O2N_SITE_RCPC],
             st.sites[O2N_SITE_SVC], st.sites[O2N_SITE_TICK], to.patch_used);
    if (R_FAILED(rc)) {
        return test_fail(t, "MapProcessCodeMemory: 0x%x", rc);
    }
    t->mapped = true;
    rc = svcSetProcessMemoryPermission(t->self, t->dst, BYTES, Perm_Rx);
    if (R_FAILED(rc)) {
        return test_fail(t, "SetProcessMemoryPermission: 0x%x", rc);
    }
    O2N_INFO("selftest: mapped at 0x%lx, running", LU(t->dst));
    o2n_logfile_pump();
    return true;
}

static void call(void *arg)
{
    Test *t = arg;
    ((void (*)(uint64_t *))(uintptr_t)t->dst)(t->word);
}

/* On a thread of its own: a fault ends that one, with a crash report, and the
   launcher goes on. */
static bool run(Test *t)
{
    static Thread thread;
    Result rc = threadCreate(&thread, call, t, NULL, 0x4000, 0x2C, -2);
    if (R_FAILED(rc)) {
        return test_fail(t, "create test thread: 0x%x", rc);
    }
    rc = threadStart(&thread);
    if (R_FAILED(rc)) {
        threadClose(&thread);
        return test_fail(t, "start test thread: 0x%x", rc);
    }
    if (R_FAILED(svcWaitSynchronizationSingle(thread.handle, 5000000000))) {
        t->mapped = t->heap = false; /* it is still in there */
        return test_fail(t, "the rewritten code did not return within 5 s");
    }
    threadClose(&thread);
    if (__atomic_load_n(&g_o2n_stop.reason, __ATOMIC_ACQUIRE) == O2N_STOP_CRASH) {
        return test_fail(t, "the rewritten code crashed (crash report above)");
    }
    return true;
}

/* A counter of 19.2 MHz in 31.25 MHz ticks, rounded down as the rewrite may. */
static uint64_t scaled(uint64_t ticks)
{
    return ticks / 384 * 625;
}

static bool check(const Test *t, uint64_t before, uint64_t after)
{
    const uint64_t *w = t->word, low = scaled(before), high = scaled(after) + 625;
    u64 cores = 0;
    svcGetInfo(&cores, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0);
    const struct {
        const char *what;
        bool good;
    } checks[] = {
        {"ldaddal old value", w[LDADD_OLD] == 10},
        {"casal old value", w[CAS_OLD] == 15},
        {"memory after casal", w[CELL] == 42},
        {"ldapr value", w[LDAPR] == 42},
        {"scaled counter", w[COUNTER] >= low && w[COUNTER] <= high},
        {"gate answer (GetInfo 33)", w[GATE_RC] == 0 && w[GATE_VALUE] == 0x1000},
        {"kernel call (GetInfo CoreMask)", w[KERNEL_RC] == 0 && w[KERNEL_VALUE] == (cores & 7)},
    };
    const char *failed = NULL;
    for (size_t k = 0; k < O2N_ARRAY_SIZE(checks); k++) {
        if (!checks[k].good) {
            O2N_ERR("selftest: %s FAILED", checks[k].what);
            failed = failed ? failed : checks[k].what;
        }
    }
    O2N_INFO("selftest: mem %lx %lx %lx %lx tick %lx [%lx..%lx] info %lx/%lx %lx/%lx", LU(w[CELL]),
             LU(w[LDADD_OLD]), LU(w[CAS_OLD]), LU(w[LDAPR]), LU(w[COUNTER]), LU(low), LU(high),
             LU(w[GATE_RC]), LU(w[GATE_VALUE]), LU(w[KERNEL_RC]), LU(w[KERNEL_VALUE]));
    return !failed || test_fail(t, "%s failed", failed);
}

static bool undo(Test *t)
{
    bool good = true;
    if (t->mapped) {
        const Result rc = svcUnmapProcessCodeMemory(t->self, t->dst, t->src, BYTES);
        if (R_FAILED(rc)) {
            O2N_ERR("selftest: unmap: 0x%x", rc);
            good = t->heap = false; /* still mapped from there */
        }
    }
    if (t->heap) {
        o2n_heap_set_extra(0, NULL);
    }
    o2n_gate_reset();
    return good;
}

int o2n_selftest(char *err, size_t errsz)
{
    static Test test;
    Test *t = &test;
    *t = (Test){.err = err, .errsz = errsz};
    t->word[CELL] = 10;
    O2N_INFO("selftest: start");
    if (!envIsNso()) {
        test_fail(t, "needs the installed NSP (this is the NRO build)");
        return -1;
    }
    o2n_gate_reset();
    memset(g_o2n_gate.svc_allowed, 0xFF, sizeof(g_o2n_gate.svc_allowed));
    g_o2n_gate.scale_ticks = true;
    g_o2n_gate.svc_trace = O2N_TRACE_ALL;
    bool good = load(t) && map(t);
    if (good) {
        const uint64_t before = armGetSystemTick();
        good = run(t) && check(t, before, armGetSystemTick());
    }
    if (good) {
        O2N_INFO("selftest: all checks passed");
    }
    if (!undo(t)) {
        good = false;
    }
    if (!good) {
        O2N_ERR("selftest: %s", err);
    }
    o2n_logfile_pump();
    return good ? 0 : -1;
}
