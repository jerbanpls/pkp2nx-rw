/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include "o2n/loader.h"

#include <switch.h>

#include "o2n/log.h"

size_t __nx_heap_size    = O2N_LAUNCHER_HEAP;
u32 __nx_fs_num_sessions = 2;

extern void o2n_svc_trampoline(void);

static Handle g_self_handle = 0;
static uint64_t g_heap_base = 0;

static void self_receiver_entry(void *arg)
{
    Handle srv = (Handle)(uintptr_t)arg;
    HipcRequest req = hipcMakeRequestInline(armGetTls(), .num_copy_handles = 0);
    (void)req;

    s32 idx = 0;
    if (R_SUCCEEDED(svcReplyAndReceive(&idx, &srv, 1, INVALID_HANDLE, UINT64_MAX))) {
        HipcParsedRequest parsed = hipcParseRequest(armGetTls());
        if (parsed.meta.num_copy_handles == 1)
            g_self_handle = parsed.data.copy_handles[0];
    }
    svcCloseHandle(srv);
}

/* After a call that needs one of the kernel's session slots: whether to try it
   again, as one may come free yet. Waits first, and gives up after a second. */
static bool slot_retry(Result rc, int *waited_ms)
{
    if (rc != KERNELRESULT(OutOfResource))
        return false;
    svcSleepThread(5000000ULL);
    *waited_ms += 5;
    return *waited_ms < 1000;
}

uint32_t o2n_sm_reopen(void)
{
    Result rc;
    int waited_ms = 0;
    do {
        rc = smInitialize();
    } while (slot_retry(rc, &waited_ms));

    if (R_FAILED(rc))
        O2N_ERR("the connection to the service manager is lost and cannot be made again: 0x%x", rc);
    else if (waited_ms > 0)
        O2N_INFO("reconnecting to sm: the session slot came back after %d ms", waited_ms);
    return rc;
}

uint32_t o2n_loader_self(uint32_t *out_rc)
{
    if (g_self_handle) {
        *out_rc = 0;
        return g_self_handle;
    }

    smExit();

    Handle srv = INVALID_HANDLE, cli = INVALID_HANDLE;
    Result rc;
    int waited_ms = 0;
    do {
        rc = svcCreateSession(&srv, &cli, 0, 0);
    } while (slot_retry(rc, &waited_ms));

    if (R_FAILED(rc)) {
        O2N_ERR("own process handle: svcCreateSession: 0x%x (no session slot after %d ms)", rc,
                waited_ms);
        *out_rc = rc;
        o2n_sm_reopen();
        return 0;
    }
    if (waited_ms > 0)
        O2N_INFO("own process handle: the session slot came back after %d ms", waited_ms);

    Thread thr;
    Result trc = threadCreate(&thr, self_receiver_entry, (void *)(uintptr_t)srv, NULL, 0x1000,
                              0x2C, -2);
    if (R_SUCCEEDED(trc)) {
        trc = threadStart(&thr);
        if (R_SUCCEEDED(trc)) {
            HipcRequest req = hipcMakeRequestInline(armGetTls(), .num_copy_handles = 1);
            req.copy_handles[0] = CUR_PROCESS_HANDLE;
            svcSendSyncRequest(cli);
            threadWaitForExit(&thr);
        }
        threadClose(&thr);
    } else {
        svcCloseHandle(srv);
    }

    svcCloseHandle(cli);
    if (R_FAILED(trc))
        O2N_ERR("own process handle: receiver thread: 0x%x", trc);

    o2n_sm_reopen();

    if (g_self_handle)
        *out_rc = 0;
    else if (R_FAILED(trc))
        *out_rc = trc;
    else
        *out_rc = MAKERESULT(Module_Libnx, LibnxError_NotFound);
    return g_self_handle;
}

uint32_t o2n_heap_set_extra(uint64_t extra, uint64_t *extra_base)
{
    void *addr     = NULL;
    uint64_t total = O2N_LAUNCHER_HEAP + extra;
    Result rc      = svcSetHeapSize(&addr, total);
    O2N_INFO("heap: SetHeapSize(0x%lx) -> 0x%x at 0x%lx", (unsigned long)total, rc,
             (unsigned long)(uintptr_t)addr);
    if (R_FAILED(rc))
        return rc;
    g_heap_base = (uint64_t)(uintptr_t)addr;
    if (extra_base) /* after the launcher's part */
        *extra_base = O2N_LAUNCHER_HEAP + g_heap_base;
    return 0;
}

uint64_t o2n_heap_base(void)
{
    if (!g_heap_base) {
        u64 val = 0;
        if (R_SUCCEEDED(svcGetInfo(&val, InfoType_HeapRegionAddress, CUR_PROCESS_HANDLE, 0)))
            g_heap_base = val;
    }
    return g_heap_base;
}

void o2n_loader_launcher_image(uint64_t *start, uint64_t *end)
{
    MemoryInfo mi = {0};
    u32 pi        = 0;
    if (R_FAILED(svcQueryMemory(&mi, &pi, (uint64_t)(uintptr_t)&o2n_svc_trampoline)))
        return;

    *start        = mi.addr;
    uint64_t cur  = mi.addr + mi.size;
    uint64_t last = cur;
    while (R_SUCCEEDED(svcQueryMemory(&mi, &pi, cur))) {
        u32 t = mi.type & 0xFFu;
        if (t != MemType_CodeStatic && t != MemType_CodeMutable)
            break;
        last = mi.addr + mi.size;
        if (last <= cur)
            break;
        cur = last;
    }
    *end = last;
}

uint32_t o2n_loader_protect_module(uint64_t base, const O2nNsoHeader *h, uint64_t size)
{
    uint32_t rc = 0;
    Handle self = o2n_loader_self(&rc);
    if (!self)
        return rc;

    uint64_t ro = h->seg[1].mem_off;
    uint64_t rw = h->seg[2].mem_off;
    const struct {
        uint64_t off, end;
        u32 perm;
    } segs[3] = {
        {0, ro, Perm_Rx},
        {ro, rw, Perm_R},
        {rw, size, Perm_Rw},
    };

    for (int i = 0; i < 3; ++i) {
        if (segs[i].end <= segs[i].off)
            continue;
        uint64_t len = segs[i].end - segs[i].off;
        Result prc   = svcSetProcessMemoryPermission(self, base + segs[i].off, len, segs[i].perm);
        if (R_FAILED(prc)) {
            O2N_ERR("SetProcessMemoryPermission(0x%lx, 0x%lx, %u) -> 0x%x",
                    (unsigned long)(base + segs[i].off), (unsigned long)len, segs[i].perm, prc);
            return prc;
        }
    }
    return 0;
}

uint32_t o2n_loader_unmap_module(uint64_t dst, uint64_t src, const O2nNsoHeader *h, uint64_t size)
{
    uint32_t rc = 0;
    Handle self = o2n_loader_self(&rc);
    if (!self)
        return rc;

    uint64_t ro = h->seg[1].mem_off;
    uint64_t rw = h->seg[2].mem_off;
    const struct {
        uint64_t off, end;
    } segs[3] = {
        {0, ro},
        {ro, rw},
        {rw, size},
    };

    uint32_t first_err = 0;
    for (int i = 0; i < 3; ++i) {
        if (segs[i].end <= segs[i].off)
            continue;
        uint64_t len = segs[i].end - segs[i].off;
        Result urc   = svcUnmapProcessCodeMemory(self, dst + segs[i].off, src + segs[i].off, len);
        if (R_FAILED(urc) && !first_err)
            first_err = urc;
    }
    return first_err;
}
