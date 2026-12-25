/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* What loading a game needs of our own process: a handle to it, its connection to sm, its
   heap, and the rights of its memory. */

#include "o2n/loader.h"

#include <switch.h>

#include "o2n/log.h"

#define LU(x) ((unsigned long)(x))

/* libnx reads these before main: the launcher's own heap, and two sessions to the SD card,
   so that the log and the game's files do not wait for each other. */
u64 __nx_heap_size = O2N_LAUNCHER_HEAP;
u32 __nx_fs_num_sessions = 2;

/* ---- sessions ---- */

/* Calls take, which needs one of the kernel's few session slots, until there is one: a slot
   can come free a little late. After a second its failure stands. */
static Result with_slot(Result (*take)(void *arg), void *arg, int *waited_ms)
{
    enum { PAUSE_MS = 5, MOST_MS = 1000 };
    Result rc = take(arg);
    for (*waited_ms = 0; rc == KERNELRESULT(OutOfResource); rc = take(arg)) {
        svcSleepThread(PAUSE_MS * 1000000ll);
        *waited_ms += PAUSE_MS;
        if (*waited_ms >= MOST_MS) {
            break;
        }
    }
    return rc;
}

static Result connect_sm(void *arg)
{
    (void)arg;
    return smInitialize();
}

uint32_t o2n_sm_reopen(void)
{
    int ms;
    const Result rc = with_slot(connect_sm, NULL, &ms);
    if (R_FAILED(rc)) {
        O2N_ERR("the connection to the service manager is lost and cannot be made again: 0x%x",
                rc);
    } else if (ms) {
        O2N_INFO("reconnecting to sm: the session slot came back after %d ms", ms);
    }
    return rc;
}

/* ---- the handle to our own process ----
   The kernel's calls for process memory refuse the pseudo handle, and nobody hands out the
   real one. But a message that carries a handle to be copied gives its receiver a real
   one, also for the pseudo handle. So we send ourselves such a message. */

typedef struct {
    Handle server, client; /* the two ends of the session */
    Handle copy;           /* what the receiver got */
} SelfMail;

static Result open_mail(void *arg)
{
    SelfMail *m = arg;
    return svcCreateSession(&m->server, &m->client, 0, 0);
}

/* The receiver, on a thread of its own: a sender waits for the answer. */
static void receive_mail(void *arg)
{
    SelfMail *m = arg;
    s32 which;
    hipcMakeRequestInline(armGetTls(), .num_copy_handles = 0); /* an empty answer to begin with */
    if (R_SUCCEEDED(svcReplyAndReceive(&which, &m->server, 1, INVALID_HANDLE, UINT64_MAX))) {
        const HipcParsedRequest got = hipcParseRequest(armGetTls());
        if (got.meta.num_copy_handles == 1) {
            m->copy = got.data.copy_handles[0];
        }
    }
    svcCloseHandle(m->server);
}

static void send_mail(const SelfMail *m)
{
    const HipcRequest request = hipcMakeRequestInline(armGetTls(), .num_copy_handles = 1);
    request.copy_handles[0] = CUR_PROCESS_HANDLE;
    svcSendSyncRequest(m->client); /* its result says less than the copy does */
}

static Result exchange_mail(SelfMail *m)
{
    Thread receiver;
    Result rc = threadCreate(&receiver, receive_mail, m, NULL, 0x1000, 0x2C, -2);
    if (R_FAILED(rc)) {
        svcCloseHandle(m->server);
        return rc;
    }
    rc = threadStart(&receiver);
    if (R_SUCCEEDED(rc)) {
        send_mail(m);
        threadWaitForExit(&receiver);
    }
    threadClose(&receiver);
    return rc;
}

/* 0, or why there is no handle. sm's session is closed meanwhile. */
static Result ask_kernel(Handle *self)
{
    SelfMail mail = {0};
    int ms;
    Result rc = with_slot(open_mail, &mail, &ms);
    if (R_FAILED(rc)) {
        O2N_ERR("own process handle: no session to ask through: 0x%x, after %d ms of tries", rc,
                ms);
        return rc;
    }
    if (ms) {
        O2N_INFO("own process handle: the session slot came back after %d ms", ms);
    }
    rc = exchange_mail(&mail);
    svcCloseHandle(mail.client);
    if (R_FAILED(rc)) {
        O2N_ERR("own process handle: no thread to receive the message: 0x%x", rc);
    }
    *self = mail.copy;
    if (mail.copy) {
        return 0;
    }
    return R_FAILED(rc) ? rc : MAKERESULT(Module_Libnx, LibnxError_NotFound);
}

uint32_t o2n_own_process(uint32_t *handle)
{
    static Handle self;
    Result rc = 0;
    if (!self) {
        smExit(); /* gives up its slot for the mail's session */
        rc = ask_kernel(&self);
        o2n_sm_reopen(); /* logs its own failure; the handle is good without it */
    }
    *handle = self;
    return rc;
}

/* ---- heap ---- */

static uint64_t g_heap; /* where it starts; 0: not asked yet */

uint32_t o2n_heap_set_extra(uint64_t bytes)
{
    void *start = NULL;
    const uint64_t all = O2N_LAUNCHER_HEAP + bytes;
    const Result rc = svcSetHeapSize(&start, all);
    O2N_INFO("heap: SetHeapSize(0x%lx) -> 0x%x at 0x%lx", LU(all), rc, LU(start));
    if (R_SUCCEEDED(rc)) {
        g_heap = (uintptr_t)start;
    }
    return rc;
}

uint64_t o2n_heap_at(uint64_t offset)
{
    if (!g_heap) {
        u64 region;
        if (R_FAILED(svcGetInfo(&region, InfoType_HeapRegionAddress, CUR_PROCESS_HANDLE, 0))) {
            return 0;
        }
        g_heap = region;
    }
    return g_heap + offset;
}

/* ---- our own image ---- */

static bool is_code(const MemoryInfo *block)
{
    const u32 state = block->type & 0xFF;
    return state == MemType_CodeStatic || state == MemType_CodeMutable;
}

void o2n_loader_own_image(O2nGateModule *image)
{
    MemoryInfo block;
    u32 page;
    /* Our first segment has the gate in it. */
    if (R_FAILED(svcQueryMemory(&block, &page, (uintptr_t)o2n_svc_trampoline))) {
        return;
    }
    uint64_t before;
    image->start = block.addr;
    image->end = block.addr + block.size;
    do {
        before = image->end;
        if (R_FAILED(svcQueryMemory(&block, &page, before)) || !is_code(&block)) {
            return;
        }
        image->end = block.addr + block.size;
    } while (image->end > before);
}

/* ---- a mapped module ---- */

typedef struct {
    uint64_t at, size; /* in the module */
    u32 rights;
} Part;

/* Its parts that are not empty, in order: code, constants, and data with what follows it.
   Each reaches to where the next one starts. Returns how many. */
static int parts_of(const O2nModuleLayout *ml, Part out[3])
{
    static const u32 rights[] = {Perm_Rx, Perm_R, Perm_Rw};
    const uint64_t edge[] = {0, ml->hdr.seg[1].mem_off, ml->hdr.seg[2].mem_off, ml->size};
    int n = 0;
    for (int k = 0; k < 3; k++) {
        if (edge[k] < edge[k + 1]) {
            out[n++] = (Part){edge[k], edge[k + 1] - edge[k], rights[k]};
        }
    }
    return n;
}

uint32_t o2n_loader_protect_module(uint64_t at, const O2nModuleLayout *ml)
{
    Part part[3];
    Handle self;
    Result rc = o2n_own_process(&self);
    const int n = parts_of(ml, part);
    for (int k = 0; k < n && R_SUCCEEDED(rc); k++) {
        const uint64_t start = at + part[k].at;
        rc = svcSetProcessMemoryPermission(self, start, part[k].size, part[k].rights);
        if (R_FAILED(rc)) {
            O2N_ERR("SetProcessMemoryPermission(0x%lx, 0x%lx, %u) -> 0x%x", LU(start),
                    LU(part[k].size), part[k].rights, rc);
        }
    }
    return rc;
}

/* All parts are tried; the first failure is what is told. */
uint32_t o2n_loader_unmap_module(uint64_t at, uint64_t from, const O2nModuleLayout *ml)
{
    Part part[3];
    Handle self;
    Result first = o2n_own_process(&self);
    if (R_FAILED(first)) {
        return first;
    }
    const int n = parts_of(ml, part);
    for (int k = 0; k < n; k++) {
        const Result rc = svcUnmapProcessCodeMemory(self, at + part[k].at, from + part[k].at,
                                                    part[k].size);
        first = R_SUCCEEDED(first) ? rc : first;
    }
    return first;
}
