/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include "o2n/boot.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "o2n/gate.h"
#include "o2n/loader.h"
#include "o2n/log.h"
#include "o2n/rewrite.h"

extern void o2n_svc_trampoline(void);

static const uint32_t g_test_code[27] = {
    0xd503237f, /* pacibsp */
    0xa9bf7bfd, /* stp x29, x30, [sp, #-16]! */
    0x910003fd, /* mov x29, sp */
    0xaa0003e9, /* mov x9, x0 */
    0xd28000aa, /* mov x10, #5 */
    0xf8fa012a, /* ldaddal x10, x10, [x9] */
    0xf900052a, /* str x10, [x9, #8] */
    0xd28001ea, /* mov x10, #15 */
    0xd280054b, /* mov x11, #42 */
    0xc8ea7d2b, /* casal x10, x11, [x9] */
    0xf900092a, /* str x10, [x9, #16] */
    0xf8bfc12a, /* ldapr x10, [x9] */
    0xf9000d2a, /* str x10, [x9, #24] */
    0xd53be02a, /* mrs x10, cntpct_el0 */
    0xf900112a, /* str x10, [x9, #32] */
    0xd2800421, /* mov x1, #33 */
    0xd2800002, /* mov x2, #0 */
    0xd2800003, /* mov x3, #0 */
    0xd4000521, /* svc #0x29 */
    0xf9001520, /* str x0, [x9, #40] */
    0xf9001921, /* str x1, [x9, #48] */
    0xd2800001, /* mov x1, #0 */
    0x929fffe2, /* mov x2, #0xffff8001 */
    0xd2800003, /* mov x3, #0 */
    0xd4000521, /* svc #0x29 */
    0xf9001d20, /* str x0, [x9, #56] */
    0xf9002121, /* str x1, [x9, #64] */
    /* note: caller expects retab via appended frame teardown? Keep exact 27 words above. */
};

typedef struct {
    void (*fn)(uint64_t *);
    uint64_t *data;
} TestArgs;

static void test_thread_fn(void *arg)
{
    TestArgs *a = (TestArgs *)arg;
    a->fn(a->data);
}

int o2n_selftest(char *err, size_t errsz)
{
    O2N_INFO("selftest: start");
    if (!envIsNso()) {
        snprintf(err, errsz, "needs the installed NSP (this is the NRO build)");
        O2N_ERR("selftest: %s", err);
        o2n_logfile_pump();
        return -1;
    }

    uint32_t rc = 0;
    Handle self = o2n_loader_self(&rc);
    if (!self) {
        snprintf(err, errsz, "own process handle: 0x%x", rc);
        O2N_ERR("selftest: %s", err);
        o2n_logfile_pump();
        return -1;
    }
    O2N_INFO("selftest: own process handle ok");

    uint64_t heap_extra = 0;
    rc                  = o2n_heap_set_extra(O2N_HEAP_ALIGN, &heap_extra);
    if (R_FAILED(rc)) {
        snprintf(err, errsz, "heap extend: 0x%x", rc);
        O2N_ERR("selftest: %s", err);
        o2n_logfile_pump();
        return -1;
    }

    uint8_t *page0 = (uint8_t *)(uintptr_t)heap_extra;
    uint8_t *page1 = page0 + 0x1000u;
    memset(page0, 0, 0x2000u);
    memcpy(page0, g_test_code, sizeof(g_test_code));

    o2n_gate_reset();
    memset(g_o2n_gate.svc_allowed, 0xFF, sizeof(g_o2n_gate.svc_allowed));
    g_o2n_gate.scale_ticks = true;
    g_o2n_gate.svc_trace   = O2N_TRACE_ALL;

    int ret        = -1;
    bool mapped    = false;
    bool keep_heap = false;
    uint64_t code  = 0;

    virtmemLock();
    VirtmemReservation *res = virtmemAddReservation(NULL, 0x2000u);
    void *found             = virtmemFindCodeMemory(0x2000u, 0x1000u);
    if (!found) {
        if (res)
            virtmemRemoveReservation(res);
        virtmemUnlock();
        snprintf(err, errsz, "no free code region");
        goto done;
    }
    code = (uint64_t)(uintptr_t)found;

    O2nRewriteOptions opts = {
        .scale_ticks = true,
        .gate_entry  = (uint64_t)(uintptr_t)&o2n_svc_trampoline,
    };
    O2nRewriteTarget target = {
        .text       = (uint32_t *)(uintptr_t)page0,
        .text_addr  = code,
        .text_words = 27u,
        .patch      = (uint32_t *)(uintptr_t)page1,
        .patch_addr = code + 0x1000u,
        .patch_cap  = 1024u,
        .patch_used = 0,
    };
    O2nRewriteStats stats = {0};
    char rw_err[128]      = {0};
    if (o2n_rewrite_apply(&target, &opts, &stats, rw_err, sizeof(rw_err)) != 0) {
        if (res)
            virtmemRemoveReservation(res);
        virtmemUnlock();
        snprintf(err, errsz, "rewrite: %s", rw_err);
        goto done;
    }

    rc = svcMapProcessCodeMemory(self, code, heap_extra, 0x2000u);
    if (res)
        virtmemRemoveReservation(res);
    virtmemUnlock();

    O2N_INFO("selftest: rewrote ret_pac %u lse %u rcpc %u svc %u tick %u (%zu patch words)",
             stats.sites[O2N_SITE_RET_PAC], stats.sites[O2N_SITE_LSE], stats.sites[O2N_SITE_RCPC],
             stats.sites[O2N_SITE_SVC], stats.sites[O2N_SITE_TICK], target.patch_used);
    if (R_FAILED(rc)) {
        snprintf(err, errsz, "MapProcessCodeMemory: 0x%x", rc);
        goto done;
    }
    mapped = true;

    rc = svcSetProcessMemoryPermission(self, code, 0x2000u, Perm_Rx);
    if (R_FAILED(rc)) {
        snprintf(err, errsz, "SetProcessMemoryPermission: 0x%x", rc);
        goto done;
    }
    o2n_logfile_pump();
    O2N_INFO("selftest: mapped at 0x%lx, running", (unsigned long)code);

    uint64_t data[12] = {10u};
    TestArgs args     = {(void (*)(uint64_t *))(uintptr_t)code, data};
    Thread thr;
    rc = threadCreate(&thr, test_thread_fn, &args, NULL, 0x4000, 0x2C, -2);
    if (R_FAILED(rc)) {
        snprintf(err, errsz, "create test thread: 0x%x", rc);
        goto done;
    }

    uint64_t t_before = armGetSystemTick();
    rc                = threadStart(&thr);
    if (R_FAILED(rc)) {
        threadClose(&thr);
        snprintf(err, errsz, "start test thread: 0x%x", rc);
        goto done;
    }

    rc = svcWaitSynchronizationSingle(thr.handle, 5000000000ULL);
    uint64_t t_after = armGetSystemTick();
    if (R_FAILED(rc)) {
        threadClose(&thr);
        keep_heap = true;
        mapped    = false;
        snprintf(err, errsz, "the rewritten code did not return within 5 s");
        goto done;
    }
    threadClose(&thr);

    if (atomic_load_explicit(&g_o2n_stop.reason, memory_order_acquire) == O2N_STOP_CRASH) {
        snprintf(err, errsz, "the rewritten code crashed (crash report above)");
        goto done;
    }

    u64 cores = 0;
    svcGetInfo(&cores, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0);
    uint64_t low  = (t_before / 384u) * 625u;
    uint64_t high = (t_after / 384u) * 625u + 625u;

    const struct {
        const char *name;
        bool ok;
    } checks[7] = {
        {"ldaddal old value", data[1] == 10u},
        {"casal old value", data[2] == 15u},
        {"memory after casal", data[0] == 42u},
        {"ldapr value", data[3] == 42u},
        {"scaled counter", data[4] >= low && data[4] <= high},
        {"gate answer (GetInfo 33)", data[5] == 0 && data[6] == 0x1000u},
        {"kernel call (GetInfo CoreMask)", data[7] == 0 && data[8] == (cores & 7u)},
    };

    bool all_ok = true;
    for (int i = 0; i < 7; ++i) {
        if (!checks[i].ok) {
            O2N_ERR("selftest: %s FAILED", checks[i].name);
            if (all_ok) {
                all_ok = false;
                snprintf(err, errsz, "%s failed", checks[i].name);
            }
        }
    }

    O2N_INFO("selftest: mem %lx %lx %lx %lx tick %lx [%lx..%lx] info %lx/%lx %lx/%lx",
             (unsigned long)data[0], (unsigned long)data[1], (unsigned long)data[2],
             (unsigned long)data[3], (unsigned long)data[4], (unsigned long)low,
             (unsigned long)high, (unsigned long)data[5], (unsigned long)data[6],
             (unsigned long)data[7], (unsigned long)data[8]);

    if (all_ok) {
        O2N_INFO("selftest: all checks passed");
        ret = 0;
    }

done:
    if (mapped) {
        Result urc = svcUnmapProcessCodeMemory(self, code, heap_extra, 0x2000u);
        if (R_FAILED(urc)) {
            O2N_ERR("selftest: unmap: 0x%x", urc);
            ret       = -1;
            keep_heap = true;
        }
    }
    if (!keep_heap)
        o2n_heap_set_extra(0, NULL);
    o2n_gate_reset();
    if (ret != 0)
        O2N_ERR("selftest: %s", err);
    o2n_logfile_pump();
    return ret;
}
