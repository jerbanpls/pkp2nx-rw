/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include "o2n/gate.h"

#include <switch/arm/counter.h>
#include <switch/arm/tls.h>
#include <switch/kernel/svc.h>
#include <switch/result.h>
#include <switch/types.h>

#include "o2n/commit.h"
#include "o2n/commit_boot.h"
#include "o2n/config.h"
#include "o2n/gfx.h"
#include "o2n/giveback.h"
#include "o2n/ipc.h"
#include "o2n/lockspin.h"
#include "o2n/log.h"
#include "o2n/spin.h"
#include "o2n/util.h"

#define RC_NOT_IMPLEMENTED 0x4201u
#define RC_INVALID_SIZE 0xCA01u
#define RC_OUT_OF_MEMORY 0xD001u
#define RC_INVALID_CURRENT_MEMORY 0xD401u
#define RC_INVALID_MEMORY_REGION 0xDC01u
#define HEAP_HEADROOM (8ull << 20)
#define YIELD_SLEEP_NS O2N_GATE_YIELD_SLEEP_NS
#define STATE_CODE 0x03u
#define STATE_CODE_DATA 0x04u
#define STATE_ALIAS_CODE 0x08u
#define STATE_ALIAS_CODE_DATA 0x09u
#define STATE_INACCESSIBLE 0x10u
#define APP_CORES 0x7ull
#define VCORE_MAX 256u
#define INFLIGHT_POINTER_SPAN 0x40000u
#define INFLIGHT_SCAN_MAX 0x100u
#define PHYS_BIG_MAP (32ull << 20)
#define PHYS_BIG_LOGGED 24u
#define PHYS_FAIL_LOGGED 8u
#define PHYS_QUERY_MAX 256u

typedef struct {
    uint8_t svc;
    int8_t addr;
    int8_t size;
    uint16_t unit;
} LazyArg;

typedef struct {
    uint64_t owner;
    uint32_t ready;
    uint32_t svc;
    uint64_t r[8];
} Inflight;

typedef struct {
    O2nGateRangeFn fn;
    void *ctx;
    bool ok;
} InflightWalk;

O2nGateSleeps g_o2n_gate_sleeps;
O2nGateConfig g_o2n_gate;
O2nStopInfo g_o2n_stop;
O2nGateStats g_o2n_gate_stats;
uint32_t g_o2n_lock_spin_mode;
bool g_o2n_lock_spin_on;
uint64_t g_o2n_frame_tls;
uint64_t g_o2n_feed_tls;
O2nFrameWaits g_o2n_feed_waits;
O2nFrameWaits g_o2n_frame_waits;
uint64_t g_o2n_hid_shmem;
uint64_t g_o2n_self_start;
uint64_t g_o2n_self_end;
O2nGatePhys g_o2n_gate_phys;

static const char *const k_svc_names[0x37] = {
    [0x01] = "SetHeapSize",
    [0x02] = "SetMemoryPermission",
    [0x03] = "SetMemoryAttribute",
    [0x04] = "MapMemory",
    [0x05] = "UnmapMemory",
    [0x06] = "QueryMemory",
    [0x07] = "ExitProcess",
    [0x08] = "CreateThread",
    [0x09] = "StartThread",
    [0x0A] = "ExitThread",
    [0x0B] = "SleepThread",
    [0x0C] = "GetThreadPriority",
    [0x0D] = "SetThreadPriority",
    [0x0E] = "GetThreadCoreMask",
    [0x0F] = "SetThreadCoreMask",
    [0x10] = "GetCurrentProcessorNumber",
    [0x11] = "SignalEvent",
    [0x12] = "ClearEvent",
    [0x13] = "MapSharedMemory",
    [0x14] = "UnmapSharedMemory",
    [0x15] = "CreateTransferMemory",
    [0x16] = "CloseHandle",
    [0x17] = "ResetSignal",
    [0x18] = "WaitSynchronization",
    [0x19] = "CancelSynchronization",
    [0x1A] = "ArbitrateLock",
    [0x1B] = "ArbitrateUnlock",
    [0x1C] = "WaitProcessWideKeyAtomic",
    [0x1D] = "SignalProcessWideKey",
    [0x1E] = "GetSystemTick",
    [0x1F] = "ConnectToNamedPort",
    [0x20] = "SendSyncRequestLight",
    [0x21] = "SendSyncRequest",
    [0x22] = "SendSyncRequestWithUserBuffer",
    [0x23] = "SendAsyncRequestWithUserBuffer",
    [0x24] = "GetProcessId",
    [0x25] = "GetThreadId",
    [0x26] = "Break",
    [0x27] = "OutputDebugString",
    [0x28] = "ReturnFromException",
    [0x29] = "GetInfo",
    [0x2A] = "FlushEntireDataCache",
    [0x2B] = "FlushDataCache",
    [0x2C] = "MapPhysicalMemory",
    [0x2D] = "UnmapPhysicalMemory",
    [0x2E] = "GetDebugFutureThreadInfo",
    [0x2F] = "GetLastThreadInfo",
    [0x30] = "GetResourceLimitLimitValue",
    [0x31] = "GetResourceLimitCurrentValue",
    [0x32] = "SetThreadActivity",
    [0x33] = "GetThreadContext3",
    [0x34] = "WaitForAddress",
    [0x35] = "SignalToAddress",
    [0x36] = "SynchronizePreemptionState",
};

static const LazyArg k_lazy_args[] = {
    {0x02, 0, 1, 1},
    {0x03, 0, 1, 1},
    {0x04, 1, 2, 1},
    {0x06, 0, -1, 0x28},
    {0x15, 1, 2, 1},
    {0x18, 1, 2, 4},
    {0x1A, 1, -1, 4},
    {0x1B, 0, -1, 4},
    {0x1C, 0, -1, 4},
    {0x1C, 1, -1, 4},
    {0x1D, 0, -1, 4},
    {0x2B, 0, 1, 1},
    {0x33, 0, -1, 0x320},
    {0x34, 0, -1, 4},
    {0x35, 0, -1, 4},
    {0x43, 1, 2, 4},
    {0x44, 1, 2, 1},
    {0x44, 3, 4, 4},
    {0x4B, 1, 2, 1},
    {0x5D, 1, 2, 1},
    {0x5E, 1, 2, 1},
    {0x5F, 1, 2, 1},
    {0x65, 1, 2, 8},
    {0x66, 1, 2, 8},
};

static const O2nGbOps k_gate_gb_ops = {
    o2n_commit_svc_unmap,
    o2n_commit_svc_map,
    o2n_safe_all_zero,
};

static bool g_yield_told;
static int g_stop_claimed;
static uint32_t g_svc_logged[0x100];
static uint32_t g_unimpl_logged[0x80];
static uint32_t g_untold_logged;
static uint32_t g_threads[O2N_GATE_MAX_THREADS];
static uint32_t g_threads_full;
static uint64_t g_thread_id[O2N_GATE_MAX_THREADS];
static int32_t g_thread_prio[O2N_GATE_MAX_THREADS];

static struct {
    uint64_t tid;
    int32_t core;
} g_vcore[VCORE_MAX];
static uint32_t g_vcore_n;
static O2nSpin g_vcore_lock;
static uint64_t g_vcore_tls[64];

static const char *g_own_names[O2N_GATE_OWN_MAX];
static uint32_t g_own_handles[O2N_GATE_OWN_MAX];
static uint32_t g_own_n;

static uint32_t g_lazy_fail_logged;
static uint32_t g_lazy_missed_logged[0x80];
static uint32_t g_gb_fail_logged;

static Inflight g_inflight[O2N_GATE_MAX_THREADS];
static uint32_t g_inflight_unknown;
static uint32_t g_inflight_why;
static O2nGateNamer g_namer;

static struct {
    uint64_t addr;
    uint64_t size;
} g_held[2];

static uint32_t g_phys_fail_logged;
static uint32_t g_phys_big_logged;
static uint32_t g_phys_oom_logged;
static uint32_t g_meminfo_logged[4];

static uint64_t g_ipc_long_ticks;
static uint32_t g_ipc_long_handle;
static uint32_t g_ipc_long_cmd;

static inline uint64_t tls_base(void) {
    uint64_t v;
    __asm__ volatile("mrs %0, tpidrro_el0" : "=r"(v));
    return v;
}

static const char *svc_name(uint32_t n) {
    if (n < O2N_ARRAY_SIZE(k_svc_names) && k_svc_names[n])
        return k_svc_names[n];
    return "?";
}

const char *o2n_gate_svc_name(uint32_t n) {
    return svc_name(n);
}

void o2n_gate_reset(void) {
    o2n_memset(&g_o2n_gate, 0, sizeof(g_o2n_gate));
    o2n_memset(&g_o2n_stop, 0, sizeof(g_o2n_stop));
    o2n_memset(&g_o2n_gate_stats, 0, sizeof(g_o2n_gate_stats));
    o2n_memset(g_svc_logged, 0, sizeof(g_svc_logged));
    o2n_memset(g_unimpl_logged, 0, sizeof(g_unimpl_logged));
    o2n_memset(g_threads, 0, sizeof(g_threads));
    o2n_memset(g_thread_id, 0, sizeof(g_thread_id));
    o2n_memset(g_thread_prio, 0, sizeof(g_thread_prio));
    __atomic_store_n(&g_stop_claimed, 0, __ATOMIC_RELEASE);
}

void o2n_gate_note_thread(uint32_t handle) {
    if (!handle)
        return;
    for (uint32_t i = 0; i < O2N_GATE_MAX_THREADS; i++) {
        uint32_t exp = 0u;
        if (__atomic_compare_exchange_n(&g_threads[i], &exp, handle, false,
                                        __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
            u64 tid = 0u;
            s32 prio = 0;
            if (R_SUCCEEDED(svcGetThreadId(&tid, handle)) &&
                R_SUCCEEDED(svcGetThreadPriority(&prio, handle))) {
                __atomic_store_n(&g_thread_prio[i], prio, __ATOMIC_RELAXED);
                __atomic_store_n(&g_thread_id[i], tid, __ATOMIC_RELEASE);
            }
            return;
        }
    }
    __atomic_store_n(&g_threads_full, 1u, __ATOMIC_RELEASE);
}

static void forget_thread(uint32_t handle) {
    for (uint32_t i = 0; i < O2N_GATE_MAX_THREADS; i++) {
        if (__atomic_load_n(&g_threads[i], __ATOMIC_ACQUIRE) == handle) {
            __atomic_store_n(&g_thread_id[i], 0u, __ATOMIC_RELEASE);
            uint32_t exp = handle;
            (void)__atomic_compare_exchange_n(&g_threads[i], &exp, 0u, false,
                                              __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
        }
    }
}

static uint32_t thread_place(uint64_t tid) {
    if (!tid)
        return O2N_GATE_MAX_THREADS;
    for (uint32_t i = 0; i < O2N_GATE_MAX_THREADS; i++) {
        if (__atomic_load_n(&g_thread_id[i], __ATOMIC_ACQUIRE) == tid)
            return i;
    }
    return O2N_GATE_MAX_THREADS;
}

int32_t o2n_gate_own_priority(uint64_t *tid) {
    u64 id = 0u;
    if (R_FAILED(svcGetThreadId(&id, CUR_THREAD_HANDLE)))
        id = 0u;
    if (tid)
        *tid = id;
    uint32_t at = thread_place(id);
    if (at >= O2N_GATE_MAX_THREADS)
        return -1;
    return __atomic_load_n(&g_thread_prio[at], __ATOMIC_ACQUIRE);
}

uint32_t o2n_gate_threads(uint32_t *out, uint32_t max) {
    uint32_t n = 0u;
    for (uint32_t i = 0; i < O2N_GATE_MAX_THREADS && n < max; i++) {
        uint32_t h = __atomic_load_n(&g_threads[i], __ATOMIC_ACQUIRE);
        if (h)
            out[n++] = h;
    }
    return n;
}

void o2n_gate_note_own_thread(const char *name, uint32_t handle) {
    uint32_t i = __atomic_fetch_add(&g_own_n, 1u, __ATOMIC_ACQ_REL);
    if (i < O2N_GATE_OWN_MAX && handle) {
        g_own_names[i] = name;
        __atomic_store_n(&g_own_handles[i], handle, __ATOMIC_RELEASE);
    }
}

uint32_t o2n_gate_own_threads(const char **names, uint32_t *handles, uint32_t max) {
    uint32_t n = 0u;
    for (uint32_t i = 0; i < O2N_GATE_OWN_MAX && n < max; i++) {
        uint32_t h = __atomic_load_n(&g_own_handles[i], __ATOMIC_ACQUIRE);
        if (h) {
            names[n] = g_own_names[i];
            handles[n] = h;
            n++;
        }
    }
    return n;
}

static uint64_t raw_info(uint32_t id) {
    uint64_t a[8];
    o2n_memset(a, 0, sizeof(a));
    a[1] = id;
    a[2] = CUR_PROCESS_HANDLE;
    o2n_svc_invoke(a, 0x29u);
    if ((uint32_t)a[0] != 0u)
        return 0u;
    uint64_t v = a[1];
    if (id == 7u || id == 22u)
        v = (v > g_o2n_gate.own_bytes) ? (v - g_o2n_gate.own_bytes) : 0u;
    return v;
}

void o2n_gate_lazy_setup(uint64_t base, uint64_t b, uint64_t cap,
                         uint64_t heap, uint64_t alias) {
    g_o2n_gate.lazy_base = base;
    g_o2n_gate.lazy_b = b;
    g_o2n_gate.lazy_cap = cap;
    g_o2n_gate.lazy_alias = alias;
    g_o2n_gate.lazy_heap = heap;
    g_o2n_gate.lazy_used7 = raw_info(7u) + HEAP_HEADROOM;
    g_o2n_gate.lazy_used22 = raw_info(22u) + HEAP_HEADROOM;
    __atomic_store_n(&g_o2n_gate.lazy, true, __ATOMIC_RELEASE);
}

static uint64_t game_heap_start(void) {
    return g_o2n_gate.heap_base + g_o2n_gate.heap_reserve;
}

static bool heap_usable(uint64_t addr, uint64_t size, MemoryInfo *mi) {
    u32 pi = 0;
    if (R_FAILED(svcQueryMemory(mi, &pi, addr))) {
        o2n_memset(mi, 0, sizeof(*mi));
        return false;
    }
    return mi->type == MemType_Heap && (mi->perm & Perm_Rw) == Perm_Rw &&
           mi->attr == 0u && addr >= mi->addr && addr + size <= mi->addr + mi->size;
}

static bool mapped_with(uint64_t addr, uint64_t size, u32 perm) {
    if (!size || addr + size < addr)
        return false;
    uint64_t end = addr + size;
    while (addr < end) {
        MemoryInfo mi;
        u32 pi = 0;
        if (R_FAILED(svcQueryMemory(&mi, &pi, addr)) ||
            mi.type == 0u || (mi.perm & perm) != perm ||
            mi.addr + mi.size <= addr)
            return false;
        addr = mi.addr + mi.size;
    }
    return true;
}

bool o2n_gate_readable(uint64_t addr, uint64_t size) {
    return mapped_with(addr, size, Perm_R);
}

bool o2n_gate_writable(uint64_t addr, uint64_t size) {
    return mapped_with(addr, size, Perm_Rw);
}

void o2n_gate_describe(uint64_t addr, char *out, unsigned outsz) {
    if (g_o2n_self_end > g_o2n_self_start && addr >= g_o2n_self_start && addr < g_o2n_self_end) {
        o2n_snprintf(out, outsz, "o2n+0x%lx", (unsigned long)(addr - g_o2n_self_start));
        return;
    }
    for (uint32_t i = 0; i < g_o2n_gate.module_count; i++) {
        const O2nGateModule *m = &g_o2n_gate.modules[i];
        if (addr >= m->start && addr < m->end) {
            o2n_snprintf(out, outsz, "%s+0x%lx", m->name, (unsigned long)(addr - m->start));
            return;
        }
    }
    if (g_o2n_gate.cave_end > g_o2n_gate.cave_start &&
        addr >= g_o2n_gate.cave_start && addr < g_o2n_gate.cave_end) {
        o2n_snprintf(out, outsz, "cave+0x%lx", (unsigned long)(addr - g_o2n_gate.cave_start));
        return;
    }
    for (uint32_t i = 0; i < g_o2n_gate.hidden_count; i++) {
        const O2nGateModule *m = &g_o2n_gate.hidden[i];
        if (addr >= m->start && addr < m->end) {
            o2n_snprintf(out, outsz, "%s+0x%lx", m->name, (unsigned long)(addr - m->start));
            return;
        }
    }
    o2n_snprintf(out, outsz, "0x%lx", (unsigned long)addr);
}

static void stop(int reason, uint64_t code, uint64_t arg0, uint64_t arg1,
                 uint64_t site, const char *what) {
    int exp = 0;
    if (!__atomic_compare_exchange_n(&g_stop_claimed, &exp, 1, false,
                                     __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return;
    u64 tid = 0u;
    (void)svcGetThreadId(&tid, CUR_THREAD_HANDLE);
    g_o2n_stop.code = code;
    g_o2n_stop.arg0 = arg0;
    g_o2n_stop.arg1 = arg1;
    g_o2n_stop.site = site;
    g_o2n_stop.thread_id = tid;
    o2n_strlcpy(g_o2n_stop.what, what ? what : "", sizeof(g_o2n_stop.what));
    __atomic_store_n(&g_o2n_stop.reason, reason, __ATOMIC_RELEASE);
}

void o2n_gate_stop(int reason, uint64_t code, uint64_t arg0, uint64_t arg1, uint64_t site) {
    stop(reason, code, arg0, arg1, site, NULL);
}

void o2n_gate_stop_what(int reason, uint64_t code, uint64_t arg0, uint64_t site, const char *what) {
    stop(reason, code, arg0, 0u, site, what);
}

_Noreturn void o2n_gate_park(void) {
    for (;;)
        svcSleepThread(1000000000000000000LL);
}

void o2n_gate_log_backtrace(int level, uint64_t fp) {
    for (int i = 0; i < 12; i++) {
        if (!fp || (fp & 0xFu) != 0u || !o2n_gate_readable(fp, 16u))
            break;
        const uint64_t *fr = (const uint64_t *)(uintptr_t)fp;
        char where[48];
        o2n_gate_describe(fr[1], where, sizeof(where));
        o2n_log(level, "  #%-2d %s", i, where);
        if (fr[0] <= fp)
            break;
        fp = fr[0];
    }
}

static void retry_check(const O2nIpcCall *c, uint64_t site, uint64_t game_fp) {
    if (!g_o2n_gate.retry_stop || c->streak < g_o2n_gate.retry_stop)
        return;
    char where[48];
    o2n_gate_describe(site, where, sizeof(where));
    if (c->req.domain) {
        O2N_ERR("game retried ipc %s.%u cmd %u %u times, failing every time (last 0x%x), at %s; stopping it",
                c->name, c->req.object_id, c->req.cmd, c->streak, c->result, where);
    } else {
        O2N_ERR("game retried ipc %s cmd %u %u times, failing every time (last 0x%x), at %s; stopping it",
                c->name, c->req.cmd, c->streak, c->result, where);
    }
    o2n_gate_log_backtrace(O2N_LOG_ERROR, game_fp);
    o2n_gate_stop(O2N_STOP_RETRY, c->result, c->req.cmd, c->handle, site);
    o2n_gate_park();
}

void o2n_gate_on_return(void) {
    O2N_ERR("game entry returned to the launcher");
    o2n_gate_stop(O2N_STOP_RETURNED, 0u, 0u, 0u, 0u);
    o2n_gate_park();
}

static uint64_t site_of(const O2nGateFrame *f) {
    const uint32_t *p = (const uint32_t *)(uintptr_t)f->lr;
    uint32_t b = p[1];
    if ((b & 0xFC000000u) != 0x14000000u)
        return 0u;
    int64_t off = ((int64_t)((uint64_t)(b & 0x3FFFFFFu) << 38)) >> 36;
    return f->lr + (uint64_t)off;
}

static uint64_t caller_of(const O2nGateFrame *f) {
    const uint64_t *s = (const uint64_t *)(const void *)(f + 1);
    return s[1];
}

static uint64_t scale_tick(uint64_t t) {
    return (t / 384ull) * 625ull + ((t % 384ull) * 625ull) / 384ull;
}

static bool allowed(uint32_t n) {
    return n < 0x100u && ((g_o2n_gate.svc_allowed[n / 8u] >> (n % 8u)) & 1u) != 0u;
}

static bool fix_meminfo_lazy(MemoryInfo *mi, uint64_t addr) {
    uint64_t b = g_o2n_gate.lazy_base;
    uint64_t end = b + g_o2n_gate.lazy_cap;
    uint64_t lim = b + __atomic_load_n(&g_o2n_commit.limit, __ATOMIC_ACQUIRE);
    if (addr < b || addr >= end) {
        if (addr < b && mi->addr + mi->size > b)
            mi->size = b - mi->addr;
        return false;
    }
    if (addr < lim) {
        uint64_t lo = mi->addr > b ? mi->addr : b;
        uint64_t hi = (mi->addr + mi->size) < lim ? (mi->addr + mi->size) : lim;
        if (mi->type == MemType_Unmapped) {
            mi->type = MemType_Heap;
            mi->perm = Perm_Rw;
            mi->attr = 0u;
            mi->ipc_refcount = 0u;
            mi->device_refcount = 0u;
        } else if (mi->type == MemType_ModuleCodeMutable ||
                   mi->type == MemType_ModuleCodeStatic) {
            if (mi->type == MemType_ModuleCodeStatic && mi->perm == Perm_None)
                mi->perm = Perm_Rw;
            mi->type = MemType_Heap;
        }
        mi->addr = lo;
        mi->size = hi - lo;
    } else {
        mi->addr = lim;
        mi->size = end - lim;
        mi->type = STATE_INACCESSIBLE;
        mi->perm = 0u;
        mi->attr = 0u;
        mi->ipc_refcount = 0u;
        mi->device_refcount = 0u;
    }
    return true;
}

static void fix_meminfo(MemoryInfo *mi, uint64_t addr) {
    if (g_o2n_gate.lazy && fix_meminfo_lazy(mi, addr))
        return;
    for (uint32_t k = 0; k < g_o2n_gate.hidden_count; k++) {
        const O2nGateModule *h = &g_o2n_gate.hidden[k];
        if (addr >= h->start && addr < h->end) {
            mi->addr = h->start;
            mi->size = h->end - h->start;
            mi->type = STATE_INACCESSIBLE;
            mi->perm = 0u;
            mi->attr = 0u;
            mi->ipc_refcount = 0u;
            mi->device_refcount = 0u;
            return;
        }
    }
    for (uint32_t k = 0; k < g_o2n_gate.hidden_count; k++) {
        const O2nGateModule *h = &g_o2n_gate.hidden[k];
        uint64_t end = mi->addr + mi->size;
        if (h->end <= addr && mi->addr < h->end) {
            mi->addr = h->end;
            mi->size = end - h->end;
        }
        end = mi->addr + mi->size;
        if (h->start > addr && end > h->start)
            mi->size = h->start - mi->addr;
    }
    if (addr >= g_o2n_gate.modules_start && addr < g_o2n_gate.modules_end) {
        if (mi->type == STATE_ALIAS_CODE)
            mi->type = STATE_CODE;
        else if (mi->type == STATE_ALIAS_CODE_DATA)
            mi->type = STATE_CODE_DATA;
    }
}

static bool in_untold_region(uint64_t addr, uint64_t size) {
    uint64_t hb = raw_info(4u), hs = raw_info(5u);
    if (hs && addr < hb + hs && hb < addr + size)
        return true;
    uint64_t ab = raw_info(2u), as = raw_info(3u);
    if (as && addr < ab + as && ab < addr + size)
        return true;
    return false;
}

static uint64_t own_cores(void) {
    return g_o2n_gate.core3 ? (APP_CORES | 8ull) : APP_CORES;
}

static uint64_t spare_cores(void) {
    uint64_t s = APP_CORES & ~(1ull << g_o2n_gate.main_core);
    return s ? s : APP_CORES;
}

static bool keep_off_main(int32_t prio) {
    return prio >= 0 && prio <= g_o2n_gate.main_prio;
}

static uint64_t fold_mask(uint64_t mask, int32_t prio) {
    uint64_t low = mask & own_cores();
    uint64_t rem = mask & ~low;
    uint64_t high = 0u;
    for (unsigned i = 3u; i < 64u; i++) {
        if (rem & (1ull << i))
            high |= 1ull << (i % 3u);
    }
    uint64_t mbit = 1ull << g_o2n_gate.main_core;
    if ((high & mbit) && !(low & mbit) && keep_off_main(prio)) {
        high &= ~mbit;
        high |= spare_cores();
    }
    return low | high;
}

static int32_t fold_core(int32_t core, int32_t prio) {
    if (core < 3 || (core == 3 && g_o2n_gate.core3))
        return core;
    int32_t c = core % 3;
    if (c == g_o2n_gate.main_core && keep_off_main(prio)) {
        uint64_t sp = spare_cores();
        int cnt = __builtin_popcountll(sp);
        int pick = (core / 3 - 1) % cnt;
        for (int i = 0; i < 3; i++) {
            if (sp & (1ull << i)) {
                if (pick == 0)
                    return i;
                pick--;
            }
        }
    }
    return c;
}

static void vcore_set(uint32_t handle, uint64_t mask) {
    u64 tid = 0u;
    if (R_FAILED(svcGetThreadId(&tid, handle)) || !tid)
        return;
    int32_t core = -1;
    if (mask && (mask & (mask - 1u)) == 0u) {
        int b = __builtin_ctzll(mask);
        if (b >= 3)
            core = b;
    }
    o2n_spin_lock(&g_vcore_lock);
    uint32_t n = g_vcore_n;
    for (uint32_t i = 0; i < n; i++) {
        if (g_vcore[i].tid == tid) {
            __atomic_store_n(&g_vcore[i].core, core, __ATOMIC_RELAXED);
            o2n_spin_unlock(&g_vcore_lock);
            return;
        }
    }
    if (core >= 0 && n < VCORE_MAX) {
        g_vcore[n].tid = tid;
        __atomic_store_n(&g_vcore[n].core, core, __ATOMIC_RELAXED);
        __atomic_store_n(&g_vcore_n, n + 1u, __ATOMIC_RELEASE);
    }
    o2n_spin_unlock(&g_vcore_lock);
}

int32_t o2n_gate_vcore_of(uint64_t tid) {
    uint32_t n = __atomic_load_n(&g_vcore_n, __ATOMIC_ACQUIRE);
    for (uint32_t i = 0; i < n; i++) {
        if (g_vcore[i].tid == tid)
            return __atomic_load_n(&g_vcore[i].core, __ATOMIC_RELAXED);
    }
    return -1;
}

static int32_t vcore_get(void) {
    uint32_t n = __atomic_load_n(&g_vcore_n, __ATOMIC_ACQUIRE);
    if (!n)
        return -1;
    uint64_t key = tls_base() >> 9;
    uint32_t idx = (uint32_t)(key & 63u);
    uint64_t entry = __atomic_load_n(&g_vcore_tls[idx], __ATOMIC_RELAXED);
    uint64_t tid;
    if ((entry >> 32) == (key & 0xFFFFFFFFull) && (entry & 0xFFFFFFFFull) != 0u) {
        tid = entry & 0xFFFFFFFFull;
    } else {
        u64 t = 0u;
        if (R_FAILED(svcGetThreadId(&t, CUR_THREAD_HANDLE)) || !t)
            return -1;
        tid = t;
        if (key <= 0xFFFFFFFFull && tid <= 0xFFFFFFFFull)
            __atomic_store_n(&g_vcore_tls[idx], (key << 32) | tid, __ATOMIC_RELAXED);
    }
    for (uint32_t i = 0; i < n; i++) {
        if (g_vcore[i].tid == tid)
            return __atomic_load_n(&g_vcore[i].core, __ATOMIC_RELAXED);
    }
    return -1;
}

static void vcore_forget(void) {
    uint64_t key = tls_base() >> 9;
    uint32_t idx = (uint32_t)(key & 63u);
    uint64_t entry = __atomic_load_n(&g_vcore_tls[idx], __ATOMIC_RELAXED);
    if ((entry >> 32) == (key & 0xFFFFFFFFull)) {
        (void)__atomic_compare_exchange_n(&g_vcore_tls[idx], &entry, 0u, false,
                                          __ATOMIC_RELAXED, __ATOMIC_RELAXED);
    }
}

static uint32_t gb_ahead(uint64_t addr, uint64_t size, uint32_t svc) {
    if (!size || !__atomic_load_n(&g_o2n_gb.bits, __ATOMIC_ACQUIRE))
        return 0u;
    uint32_t t = 0u;
    uint32_t rc;
    for (;;) {
        rc = o2n_gb_back(&g_o2n_gb, addr, size, &k_gate_gb_ops);
        if (!o2n_commit_rc_waits(rc) || t >= O2N_COMMIT_OOM_TRIES)
            break;
        if (o2n_commit_oom_wait(&g_o2n_commit))
            t++;
    }
    if (rc != 0u && !__atomic_exchange_n(&g_gb_fail_logged, 1u, __ATOMIC_RELAXED)) {
        O2N_ERR("game memory: mapping what a GPU-only pool gave back in [0x%lx, +0x%lx) "
                "before svc 0x%x failed: 0x%x",
                (unsigned long)addr, (unsigned long)size, svc, rc);
    }
    return rc;
}

static void lazy_map(uint64_t addr, uint64_t size, uint32_t svc) {
    (void)gb_ahead(addr, size, svc);
    uint64_t failed = 0u;
    uint32_t t = 0u;
    uint32_t rc;
    for (;;) {
        rc = o2n_commit_try_range(&g_o2n_commit, addr, size, &failed);
        if (!o2n_commit_rc_waits(rc) || t >= O2N_COMMIT_OOM_TRIES)
            break;
        if (o2n_commit_oom_wait(&g_o2n_commit))
            t++;
    }
    if (rc != 0u) {
        o2n_commit_note_fail(&g_o2n_commit, failed, rc);
        if (!__atomic_exchange_n(&g_lazy_fail_logged, 1u, __ATOMIC_RELAXED)) {
            O2N_ERR("lazy memory: mapping [0x%lx, +0x%lx) before svc 0x%x failed: 0x%x, %lu MiB mapped",
                    (unsigned long)addr, (unsigned long)size, svc, rc,
                    (unsigned long)(o2n_commit_bytes(&g_o2n_commit) >> 20));
        }
    }
}

uint32_t o2n_gate_commit(uint64_t addr, uint64_t size) {
    uint32_t grc = gb_ahead(addr, size, 0u);
    if (grc != 0u)
        return grc;
    if (!g_o2n_gate.lazy || !size)
        return 0u;
    uint64_t failed = 0u;
    uint32_t t = 0u;
    uint32_t rc;
    for (;;) {
        rc = o2n_commit_try_range(&g_o2n_commit, addr, size, &failed);
        if (!o2n_commit_rc_waits(rc) || t >= O2N_COMMIT_OOM_TRIES)
            break;
        if (o2n_commit_oom_wait(&g_o2n_commit))
            t++;
    }
    if (rc != 0u)
        o2n_commit_note_fail(&g_o2n_commit, failed, rc);
    return rc;
}

static void copy_name(char *dst, size_t dstsz, uint64_t src, size_t max) {
    if (!dstsz)
        return;
    dst[0] = '\0';
    (void)o2n_gate_commit(src, max);
    if (!o2n_gate_readable(src, 1u))
        return;
    size_t lim = dstsz - 1u;
    if (max < lim)
        lim = max;
    const char *p = (const char *)(uintptr_t)src;
    size_t i = 0u;
    for (; i < lim && o2n_gate_readable(src + i, 1u) && p[i]; i++) {
        unsigned char ch = (unsigned char)p[i];
        dst[i] = (ch >= 0x20u && ch < 0x7Fu) ? (char)ch : '?';
    }
    dst[i] = '\0';
}

static void trace(uint32_t n, const uint64_t *in, const uint64_t *out,
                  uint64_t site, const char *note) {
    if (g_o2n_gate.svc_trace == O2N_TRACE_OFF)
        return;
    if (g_o2n_gate.svc_trace == O2N_TRACE_FIRST) {
        if (__atomic_fetch_add(&g_svc_logged[n & 0xFFu], 1u, __ATOMIC_RELAXED) >= 4u)
            return;
    }
    char where[48];
    o2n_gate_describe(site, where, sizeof(where));
    O2N_INFO("svc %02x %s @%s (%lx %lx %lx %lx) -> %x %lx%s%s",
             n, svc_name(n), where,
             (unsigned long)in[0], (unsigned long)in[1],
             (unsigned long)in[2], (unsigned long)in[3],
             (unsigned)out[0], (unsigned long)out[1],
             note ? " " : "", note ? note : "");
}

static bool lazy_info(uint32_t id, uint64_t *r, const char **note) {
    if (!g_o2n_gate.lazy || r[2] != CUR_PROCESS_HANDLE || r[3] != 0u)
        return false;
    uint64_t v;
    switch (id) {
    case 3u:
        v = (g_o2n_gate.lazy_side ? g_o2n_gate.lazy_side : g_o2n_gate.lazy_b) -
            g_o2n_gate.lazy_alias;
        break;
    case 4u:
        v = g_o2n_gate.lazy_base;
        break;
    case 5u:
        v = g_o2n_gate.lazy_cap;
        break;
    case 6u:
        v = g_o2n_gate.lazy_used7 + g_o2n_gate.lazy_heap;
        break;
    case 21u:
        v = g_o2n_gate.lazy_used22 + g_o2n_gate.lazy_heap;
        break;
    case 7u:
    case 22u: {
        uint64_t raw = raw_info(id);
        uint64_t mapped = o2n_commit_bytes(&g_o2n_commit);
        uint64_t lim = __atomic_load_n(&g_o2n_commit.limit, __ATOMIC_ACQUIRE);
        v = (raw > mapped ? raw - mapped : 0u) + HEAP_HEADROOM + lim;
        break;
    }
    default:
        return false;
    }
    r[0] = 0u;
    r[1] = v;
    *note = "(lazy heap)";
    return true;
}

static void svc_get_info(uint64_t *r, const char **note) {
    uint32_t id = (uint32_t)r[1];
    if (lazy_info(id, r, note))
        return;
    if (id == 0u && r[2] == CUR_PROCESS_HANDLE) {
        o2n_svc_invoke(r, 0x29u);
        if ((uint32_t)r[0] == 0u)
            r[1] &= APP_CORES;
        return;
    }
    if (id == 29u || id == 30u) {
        uint64_t a[8], s[8];
        o2n_memset(a, 0, sizeof(a));
        o2n_memset(s, 0, sizeof(s));
        a[1] = 2u; a[2] = r[2];
        s[1] = 3u; s[2] = r[2];
        o2n_svc_invoke(a, 0x29u);
        o2n_svc_invoke(s, 0x29u);
        r[0] = a[0] ? a[0] : s[0];
        r[1] = (id == 29u) ? (a[1] + s[1]) : 0u;
        *note = "(gate answer, unverified)";
        return;
    }
    if (id == 31u || id == 32u) {
        r[0] = 0u;
        r[1] = 0u;
        *note = "(gate answer, unverified)";
        return;
    }
    if (id == 33u) {
        r[0] = 0u;
        r[1] = 0x1000u;
        *note = "(gate answer, unverified)";
        return;
    }
    if ((id == 4u || id == 5u) && r[2] == CUR_PROCESS_HANDLE) {
        uint64_t a[8], s[8];
        o2n_memset(a, 0, sizeof(a));
        o2n_memset(s, 0, sizeof(s));
        a[1] = 4u; a[2] = CUR_PROCESS_HANDLE;
        s[1] = 5u; s[2] = CUR_PROCESS_HANDLE;
        o2n_svc_invoke(a, 0x29u);
        o2n_svc_invoke(s, 0x29u);
        uint64_t gstart = game_heap_start();
        uint64_t kend = a[1] + s[1];
        r[0] = a[0] ? a[0] : s[0];
        r[1] = (id == 4u) ? gstart : (kend > gstart ? kend - gstart : 0u);
        *note = "(virtualized)";
        return;
    }
    if (id == 7u && r[2] == CUR_PROCESS_HANDLE) {
        o2n_svc_invoke(r, 0x29u);
        if ((uint32_t)r[0] == 0u) {
            r[1] = (r[1] > g_o2n_gate.own_bytes ? r[1] - g_o2n_gate.own_bytes : 0u) + HEAP_HEADROOM;
            *note = "(+8 MiB launcher headroom)";
        }
        return;
    }
    if (id == 22u && r[2] == CUR_PROCESS_HANDLE) {
        o2n_svc_invoke(r, 0x29u);
        if ((uint32_t)r[0] == 0u)
            r[1] = (r[1] > g_o2n_gate.own_bytes ? r[1] - g_o2n_gate.own_bytes : 0u);
        return;
    }
    o2n_svc_invoke(r, 0x29u);
    if ((uint32_t)r[0] == 0u && g_o2n_gate.scale_ticks && (id == 10u || id == 25u)) {
        r[1] = scale_tick(r[1]);
        *note = "(ticks scaled)";
    }
}

static void log_memory_info(const uint64_t *in, const uint64_t *out, const char *note) {
    static const uint32_t ids[4] = {6u, 7u, 21u, 22u};
    uint32_t id = (uint32_t)in[1];
    for (int i = 0; i < 4; i++) {
        if (ids[i] == id) {
            if (!__atomic_exchange_n(&g_meminfo_logged[i], 1u, __ATOMIC_RELAXED)) {
                O2N_INFO("game GetInfo %u (handle 0x%lx, sub %lu) -> 0x%x, 0x%lx (%lu MiB) %s; first use of this ID",
                         id, (unsigned long)in[2], (unsigned long)in[3],
                         (unsigned)out[0], (unsigned long)out[1],
                         (unsigned long)(out[1] >> 20), note ? note : "");
            }
            return;
        }
    }
}

static void lazy_args(uint32_t n, const uint64_t *r) {
    for (size_t i = 0; i < O2N_ARRAY_SIZE(k_lazy_args); i++) {
        if (k_lazy_args[i].svc != n)
            continue;
        uint64_t size = (k_lazy_args[i].size >= 0)
                            ? r[k_lazy_args[i].size] * (uint64_t)k_lazy_args[i].unit
                            : (uint64_t)k_lazy_args[i].unit;
        lazy_map(r[k_lazy_args[i].addr], size, n);
    }
}

static bool own_inside(uint64_t v) {
    return __atomic_load_n(&g_o2n_gb.own, __ATOMIC_ACQUIRE) &&
           (v - g_o2n_gb.base < g_o2n_gb.size);
}

static void own_pointers(uint64_t addr, uint64_t size, uint32_t svc) {
    if (!__atomic_load_n(&g_o2n_gb.own, __ATOMIC_ACQUIRE) ||
        !size || size > INFLIGHT_SCAN_MAX || (addr & 7u) != 0u ||
        !o2n_gate_readable(addr, size))
        return;
    const uint64_t *w = (const uint64_t *)(uintptr_t)addr;
    for (size_t i = 0; i < size / 8u; i++) {
        if (own_inside(w[i]))
            (void)gb_ahead(w[i] & ~0xFFFull, INFLIGHT_POINTER_SPAN, svc);
    }
}

static void lazy_ipc_range(void *ctx, uint64_t addr, uint64_t size) {
    uint32_t svc = *(const uint32_t *)ctx;
    lazy_map(addr, size, svc);
    own_pointers(addr, size, svc);
}

static void lazy_ipc(uint32_t svc, uint32_t handle, void *msg, size_t cap, bool user_buffer) {
    if (user_buffer)
        lazy_map((uint64_t)(uintptr_t)msg, cap, svc);
    if (handle)
        (void)o2n_ipc_trim_file_read(handle, msg, cap);
    (void)o2n_ipc_buffers(msg, cap, lazy_ipc_range, &svc);
    size_t scan = cap < INFLIGHT_SCAN_MAX ? cap : INFLIGHT_SCAN_MAX;
    own_pointers((uint64_t)(uintptr_t)msg, scan, svc);
}

static Inflight *inflight_claim(uint32_t n, const uint64_t *r) {
    uint64_t tls = (uint64_t)(uintptr_t)armGetTls();
    uint32_t start = (uint32_t)((tls >> 9) % O2N_GATE_MAX_THREADS);
    for (uint32_t k = 0; k < O2N_GATE_MAX_THREADS; k++) {
        Inflight *e = &g_inflight[(start + k) % O2N_GATE_MAX_THREADS];
        if (__atomic_load_n(&e->owner, __ATOMIC_RELAXED) != 0u)
            continue;
        uint64_t exp = 0u;
        if (__atomic_compare_exchange_n(&e->owner, &exp, tls, false,
                                        __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
            e->svc = n;
            o2n_memcpy(e->r, r, sizeof(e->r));
            __atomic_store_n(&e->ready, 1u, __ATOMIC_RELEASE);
            return e;
        }
    }
    __atomic_fetch_add(&g_inflight_unknown, 1u, __ATOMIC_ACQ_REL);
    return NULL;
}

static void inflight_release(Inflight *e) {
    if (!e) {
        __atomic_fetch_sub(&g_inflight_unknown, 1u, __ATOMIC_ACQ_REL);
        return;
    }
    __atomic_store_n(&e->ready, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&e->owner, 0u, __ATOMIC_RELEASE);
}

void o2n_gate_hold(uint64_t a, uint64_t a_size, uint64_t b, uint64_t b_size) {
    __atomic_store_n(&g_held[0].size, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_held[1].size, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_held[0].addr, a, __ATOMIC_RELAXED);
    __atomic_store_n(&g_held[1].addr, b, __ATOMIC_RELAXED);
    __atomic_store_n(&g_held[0].size, a_size, __ATOMIC_RELEASE);
    __atomic_store_n(&g_held[1].size, b_size, __ATOMIC_RELEASE);
}

void o2n_gate_inflight_slots(uint32_t *taken, uint32_t *without) {
    uint32_t n = 0u;
    for (uint32_t i = 0; i < O2N_GATE_MAX_THREADS; i++) {
        if (__atomic_load_n(&g_inflight[i].owner, __ATOMIC_RELAXED) != 0u)
            n++;
    }
    *taken = n;
    *without = __atomic_load_n(&g_inflight_unknown, __ATOMIC_RELAXED);
}

uint32_t o2n_gate_inflight_why(void) {
    return __atomic_load_n(&g_inflight_why, __ATOMIC_ACQUIRE);
}

void o2n_gate_inflight_namer(O2nGateNamer *out) {
    *out = g_namer;
}

static void inflight_pointers(InflightWalk *w, uint64_t addr, uint64_t size) {
    if (!size || size > INFLIGHT_SCAN_MAX || (addr & 7u) != 0u ||
        !o2n_gate_readable(addr, size))
        return;
    const uint64_t *p = (const uint64_t *)(uintptr_t)addr;
    for (size_t i = 0; i < size / 8u; i++) {
        uint64_t v = p[i];
        if (o2n_commit_inside(&g_o2n_commit, v) || own_inside(v)) {
            g_namer.kind = O2N_GATE_NAMED_PTR;
            w->fn(w->ctx, v & ~0xFFFull, INFLIGHT_POINTER_SPAN);
        }
    }
}

static void inflight_buffer(void *ctx, uint64_t addr, uint64_t size) {
    InflightWalk *w = (InflightWalk *)ctx;
    g_namer.kind = O2N_GATE_NAMED_BUF;
    w->fn(w->ctx, addr, size);
    inflight_pointers(w, addr, size);
}

static bool inflight_ipc(InflightWalk *w, uint64_t msg, uint64_t cap) {
    if (!cap || cap > 0x10000u || !o2n_gate_readable(msg, cap)) {
        w->ok = false;
        return false;
    }
    if (o2n_ipc_buffers((const void *)(uintptr_t)msg, (size_t)cap, inflight_buffer, w) < 0) {
        w->ok = false;
        return false;
    }
    uint64_t scan = cap < INFLIGHT_SCAN_MAX ? cap : INFLIGHT_SCAN_MAX;
    inflight_pointers(w, msg, scan);
    return true;
}

bool o2n_gate_inflight(O2nGateRangeFn fn, void *ctx) {
    uint32_t why = 0u;
    if (__atomic_load_n(&g_inflight_unknown, __ATOMIC_ACQUIRE) != 0u)
        why |= O2N_GATE_REFUSED_NO_SLOT;
    if (__atomic_load_n(&g_threads_full, __ATOMIC_ACQUIRE) != 0u)
        why |= O2N_GATE_REFUSED_THREADS;
    if (why) {
        __atomic_store_n(&g_inflight_why, why, __ATOMIC_RELEASE);
        return false;
    }
    for (int i = 0; i < 2; i++) {
        uint64_t sz = __atomic_load_n(&g_held[i].size, __ATOMIC_ACQUIRE);
        if (sz) {
            g_namer.svc = 0u;
            g_namer.kind = O2N_GATE_NAMED_HOLD;
            g_namer.owner = 0u;
            fn(ctx, __atomic_load_n(&g_held[i].addr, __ATOMIC_RELAXED), sz);
        }
    }
    InflightWalk w = {fn, ctx, true};
    for (uint32_t i = 0; i < O2N_GATE_MAX_THREADS; i++) {
        Inflight *e = &g_inflight[i];
        uint64_t owner = __atomic_load_n(&e->owner, __ATOMIC_ACQUIRE);
        if (!owner || !__atomic_load_n(&e->ready, __ATOMIC_ACQUIRE))
            continue;
        uint32_t n = e->svc;
        g_namer.svc = n;
        g_namer.owner = owner;
        g_namer.kind = O2N_GATE_NAMED_ARG;
        for (size_t k = 0; k < O2N_ARRAY_SIZE(k_lazy_args); k++) {
            if (k_lazy_args[k].svc != n)
                continue;
            uint64_t sz = (k_lazy_args[k].size >= 0)
                              ? e->r[k_lazy_args[k].size] * (uint64_t)k_lazy_args[k].unit
                              : (uint64_t)k_lazy_args[k].unit;
            fn(ctx, e->r[k_lazy_args[k].addr], sz);
        }
        if (n == 0x21u || n == 0x43u) {
            (void)inflight_ipc(&w, owner, 0x100u);
        } else if (n == 0x22u) {
            g_namer.kind = O2N_GATE_NAMED_MSG;
            fn(ctx, e->r[0], e->r[1]);
            (void)inflight_ipc(&w, e->r[0], e->r[1]);
        } else if (n == 0x23u || n == 0x44u) {
            g_namer.kind = O2N_GATE_NAMED_MSG;
            fn(ctx, e->r[1], e->r[2]);
            (void)inflight_ipc(&w, e->r[1], e->r[2]);
        }
    }
    if (!w.ok)
        __atomic_store_n(&g_inflight_why, O2N_GATE_REFUSED_IPC, __ATOMIC_RELEASE);
    return w.ok;
}

static uint64_t gate_tick(void) {
    return armGetSystemTick();
}

static bool lock_spin(uint64_t *r) {
    static uint64_t limit = 0u;
    if ((r[1] & 3u) != 0u)
        return false;
    if (!limit)
        limit = armNsToTicks(O2N_LOCK_SPIN_NS);
    uint64_t spent = 0u;
    uint32_t seen = 0u;
    bool changed = o2n_lock_spin((uint32_t *)(uintptr_t)r[1],
                                 (uint32_t)r[0] | O2N_LOCK_WAIT_BIT,
                                 limit, gate_tick, &spent, &seen);
    __atomic_fetch_add(&g_o2n_gate_stats.lock_spins, 1u, __ATOMIC_RELAXED);
    __atomic_fetch_add(&g_o2n_gate_stats.lock_spin_ticks, spent, __ATOMIC_RELAXED);
    if (changed) {
        if (seen != 0u)
            __atomic_fetch_add(&g_o2n_gate_stats.lock_spin_moved, 1u, __ATOMIC_RELAXED);
        else
            __atomic_fetch_add(&g_o2n_gate_stats.lock_spin_freed, 1u, __ATOMIC_RELAXED);
        r[0] = 0u;
        return true;
    }
    return false;
}

static void lazy_check(uint32_t n, const uint64_t *in, const uint64_t *out) {
    uint32_t rc = (uint32_t)out[0];
    if (rc != 0xD401u && rc != 0xCC01u && rc != 0xE601u && rc != 0xDC01u && rc != 0x20401u)
        return;
    for (int k = 0; k < 6; k++) {
        if (own_inside(in[k]) && o2n_gb_is_out(&g_o2n_gb, in[k])) {
            if (n < 0x80u && !__atomic_exchange_n(&g_lazy_missed_logged[n], 1u, __ATOMIC_RELAXED)) {
                O2N_ERR("game memory: svc 0x%x (%s) failed with 0x%x and x%d = 0x%lx is in a chunk "
                        "own-memory reclaims gave back; nothing mapped it before the call",
                        n, svc_name(n), rc, k, (unsigned long)in[k]);
            }
            return;
        }
        if (o2n_commit_inside(&g_o2n_commit, in[k]) && !o2n_commit_mapped(&g_o2n_commit, in[k])) {
            if (n < 0x80u && !__atomic_exchange_n(&g_lazy_missed_logged[n], 1u, __ATOMIC_RELAXED)) {
                O2N_ERR("lazy memory: svc 0x%x (%s) failed with 0x%x and x%d = 0x%lx is an unmapped "
                        "heap chunk; nothing mapped it before the call",
                        n, svc_name(n), rc, k, (unsigned long)in[k]);
            }
            return;
        }
    }
}

static uint64_t mapped_in(uint64_t addr, uint64_t size) {
    uint64_t end = addr + size;
    uint64_t sum = 0u;
    for (uint32_t i = 0; i < PHYS_QUERY_MAX && addr < end; i++) {
        uint64_t q[8];
        o2n_memset(q, 0, sizeof(q));
        MemoryInfo mi;
        q[0] = (uint64_t)(uintptr_t)&mi;
        q[2] = addr;
        o2n_svc_invoke(q, 0x06u);
        if ((uint32_t)q[0] != 0u || mi.addr + mi.size <= addr)
            return UINT64_MAX;
        uint64_t next = (mi.addr + mi.size < end) ? (mi.addr + mi.size) : end;
        if ((mi.type & 0xFFu) != 0u)
            sum += next - addr;
        addr = next;
    }
    return addr < end ? UINT64_MAX : sum;
}

static void phys_call(uint32_t n, const uint64_t *in, uint64_t *r, uint64_t site) {
    uint64_t before = mapped_in(in[0], in[1]);
    o2n_svc_invoke(r, n);
    uint32_t rc = (uint32_t)r[0];

    uint32_t tries = 0u;
    if (n == 0x2Cu) {
        uint32_t timed = 0u;
        uint32_t empty0 = __atomic_load_n(&g_o2n_commit.oom_empty, __ATOMIC_ACQUIRE);
        while (o2n_commit_rc_waits(rc) && timed < O2N_COMMIT_OOM_TRIES &&
               (__atomic_load_n(&g_o2n_commit.oom_empty, __ATOMIC_ACQUIRE) - empty0) < 2u) {
            if (o2n_commit_oom_wait(&g_o2n_commit))
                timed++;
            tries++;
            o2n_memcpy(r, in, sizeof(uint64_t) * 8u);
            o2n_svc_invoke(r, n);
            rc = (uint32_t)r[0];
        }
        if (tries > 0u) {
            if (rc != 0u)
                __atomic_fetch_add(&g_o2n_gate_phys.oom_failed, 1u, __ATOMIC_RELAXED);
            else
                __atomic_fetch_add(&g_o2n_gate_phys.oom_waited, 1u, __ATOMIC_RELAXED);
            if (__atomic_fetch_add(&g_phys_oom_logged, 1u, __ATOMIC_RELAXED) < PHYS_FAIL_LOGGED) {
                char where[48];
                o2n_gate_describe(site, where, sizeof(where));
                O2N_INFO("game memory: MapPhysicalMemory(0x%lx, %lu KiB) at %s %s after %u waits of up to %u ms for a reclaim pass",
                         (unsigned long)in[0], (unsigned long)(in[1] >> 10), where,
                         rc == 0u ? "succeeded" : "still failed",
                         tries, (unsigned)(O2N_COMMIT_OOM_WAIT_NS / 1000000ull));
            }
        }
    }

    if (rc != 0u) {
        if (n == 0x2Du)
            return;
        uint64_t k = __atomic_fetch_add(&g_o2n_gate_phys.failed, 1u, __ATOMIC_RELAXED);
        uint32_t z = 0u;
        (void)__atomic_compare_exchange_n(&g_o2n_gate_phys.first_rc, &z, rc, false,
                                          __ATOMIC_RELAXED, __ATOMIC_RELAXED);
        __atomic_store_n(&g_o2n_gate_phys.pending, 1u, __ATOMIC_RELAXED);
        if (__atomic_fetch_add(&g_phys_fail_logged, 1u, __ATOMIC_RELAXED) < PHYS_FAIL_LOGGED ||
            (k & 63u) == 0u) {
            char where[48];
            o2n_gate_describe(site, where, sizeof(where));
            uint64_t used = raw_info(7u), total = raw_info(6u);
            uint64_t free_mib = (total > used ? total - used : 0u) >> 20;
            O2N_ERR("game memory: MapPhysicalMemory(0x%lx, %lu KiB) at %s failed with 0x%x "
                    "(failure %lu%s); the game has %lu MiB mapped itself (%lu MiB of it given back by the runtime), "
                    "lazy memory %lu MiB; %lu MiB free in the process",
                    (unsigned long)in[0], (unsigned long)(in[1] >> 10), where, rc,
                    (unsigned long)(k + 1u), tries ? ", after wait" : "",
                    (unsigned long)(__atomic_load_n(&g_o2n_gate_phys.mapped, __ATOMIC_RELAXED) >> 20),
                    (unsigned long)(__atomic_load_n(&g_o2n_gb.out, __ATOMIC_RELAXED) >> 20),
                    (unsigned long)(o2n_commit_bytes(&g_o2n_commit) >> 20),
                    (unsigned long)free_mib);
        }
        return;
    }

    uint64_t after = mapped_in(in[0], in[1]);
    o2n_nvn_gb_forget(in[0], in[1]);
    if (n == 0x2Cu) {
        uint64_t added = (before == UINT64_MAX || after == UINT64_MAX || after < before)
                             ? in[1]
                             : (after - before);
        uint64_t cur = __atomic_add_fetch(&g_o2n_gate_phys.mapped, added, __ATOMIC_RELAXED);
        __atomic_fetch_add(&g_o2n_gate_phys.maps, 1u, __ATOMIC_RELAXED);
        uint64_t peak = __atomic_load_n(&g_o2n_gate_phys.peak, __ATOMIC_RELAXED);
        while (cur > peak &&
               !__atomic_compare_exchange_n(&g_o2n_gate_phys.peak, &peak, cur, true,
                                            __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
        }
        bool after_fail = (__atomic_exchange_n(&g_o2n_gate_phys.pending, 0u, __ATOMIC_RELAXED) != 0u);
        if (after_fail || (added >= PHYS_BIG_MAP &&
                           __atomic_fetch_add(&g_phys_big_logged, 1u, __ATOMIC_RELAXED) < PHYS_BIG_LOGGED)) {
            char where[48];
            o2n_gate_describe(site, where, sizeof(where));
            O2N_INFO("game memory: MapPhysicalMemory(0x%lx, %lu MiB) at %s (+%lu MiB)",
                     (unsigned long)in[0], (unsigned long)(in[1] >> 20), where,
                     (unsigned long)(added >> 20));
        }
    } else {
        uint64_t gone = (before == UINT64_MAX || after == UINT64_MAX || before < after)
                            ? in[1]
                            : (before - after);
        uint64_t cur = __atomic_load_n(&g_o2n_gate_phys.mapped, __ATOMIC_RELAXED);
        for (;;) {
            uint64_t next = (cur > gone) ? (cur - gone) : 0u;
            if (__atomic_compare_exchange_n(&g_o2n_gate_phys.mapped, &cur, next, true,
                                            __ATOMIC_RELAXED, __ATOMIC_RELAXED))
                break;
        }
        __atomic_fetch_add(&g_o2n_gate_phys.unmaps, 1u, __ATOMIC_RELAXED);
        if (gone >= PHYS_BIG_MAP &&
            __atomic_fetch_add(&g_phys_big_logged, 1u, __ATOMIC_RELAXED) < PHYS_BIG_LOGGED) {
            char where[48];
            o2n_gate_describe(site, where, sizeof(where));
            O2N_INFO("game memory: UnmapPhysicalMemory(0x%lx, %lu MiB) at %s (-%lu MiB)",
                     (unsigned long)in[0], (unsigned long)(in[1] >> 20), where,
                     (unsigned long)(gone >> 20));
        }
    }
}

void o2n_gate_phys_status(bool final) {
    static uint64_t last = 0u;
    uint64_t maps = __atomic_load_n(&g_o2n_gate_phys.maps, __ATOMIC_RELAXED);
    uint64_t unmaps = __atomic_load_n(&g_o2n_gate_phys.unmaps, __ATOMIC_RELAXED);
    uint64_t failed = __atomic_load_n(&g_o2n_gate_phys.failed, __ATOMIC_RELAXED);
    uint64_t calls = maps + unmaps + failed;
    if (!calls || (!final && calls == last))
        return;
    last = calls;
    uint64_t used = raw_info(7u), total = raw_info(6u);
    O2N_INFO("game memory: mapped %lu MiB (peak %lu MiB, %lu maps, %lu unmaps, %lu failed, %lu oom waited); %lu MiB free",
             (unsigned long)(__atomic_load_n(&g_o2n_gate_phys.mapped, __ATOMIC_RELAXED) >> 20),
             (unsigned long)(__atomic_load_n(&g_o2n_gate_phys.peak, __ATOMIC_RELAXED) >> 20),
             (unsigned long)maps, (unsigned long)unmaps, (unsigned long)failed,
             (unsigned long)__atomic_load_n(&g_o2n_gate_phys.oom_waited, __ATOMIC_RELAXED),
             (unsigned long)((total > used ? total - used : 0u) >> 20));
}

void o2n_ipc_frame_longest(uint64_t *ticks, uint32_t *handle, uint32_t *cmd) {
    *handle = __atomic_load_n(&g_ipc_long_handle, __ATOMIC_RELAXED);
    *cmd = __atomic_load_n(&g_ipc_long_cmd, __ATOMIC_RELAXED);
    *ticks = __atomic_exchange_n(&g_ipc_long_ticks, 0u, __ATOMIC_ACQ_REL);
}

static void ipc_long_note(uint64_t ticks, uint32_t handle, uint32_t cmd) {
    uint64_t cur = __atomic_load_n(&g_ipc_long_ticks, __ATOMIC_RELAXED);
    while (ticks > cur) {
        if (__atomic_compare_exchange_n(&g_ipc_long_ticks, &cur, ticks, true,
                                        __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
            __atomic_store_n(&g_ipc_long_handle, handle, __ATOMIC_RELAXED);
            __atomic_store_n(&g_ipc_long_cmd, cmd, __ATOMIC_RELAXED);
            break;
        }
    }
}

static uint32_t runtime_send(void *ctx, uint32_t handle, void *msg, size_t cap) {
    uint32_t svc = *(const uint32_t *)ctx;
    if (svc == 0x22u)
        return svcSendSyncRequestWithUserBuffer(msg, cap, handle);
    return svcSendSyncRequest(handle);
}

static void send_request(uint64_t *r, uint32_t svc, uint32_t handle, void *msg,
                         size_t cap, uint64_t site, uint64_t game_fp) {
    if (g_o2n_gate.lazy)
        lazy_ipc(svc, handle, msg, cap, svc == 0x22u);
    O2nIpcCall c;
    o2n_ipc_begin(&c, handle, msg, cap);
    c.send = runtime_send;
    c.send_ctx = &svc;
    (void)o2n_ipc_translate(&c, msg, cap);
    uint32_t closes[O2N_IPC_MAX_HANDLES];
    uint32_t n_close = 0u;
    if (o2n_ipc_local(&c, msg, cap, closes, &n_close)) {
        for (uint32_t i = 0; i < n_close; i++) {
            o2n_ipc_forget(closes[i]);
            (void)svcCloseHandle(closes[i]);
        }
        r[0] = c.local_kernel_rc;
    } else if (c.fs) {
        bool busy = o2n_ipc_fs_enter();
        uint64_t t0 = armGetSystemTick();
        o2n_svc_invoke(r, svc);
        uint64_t dt = armGetSystemTick() - t0;
        o2n_ipc_fs_leave(busy ? (uint32_t)(armTicksToNs(dt) / 1000ull) : 0u);
        ipc_long_note(dt, handle, c.req.cmd);
    } else {
        uint64_t t0 = armGetSystemTick();
        o2n_svc_invoke(r, svc);
        ipc_long_note(armGetSystemTick() - t0, handle, c.req.cmd);
    }
    o2n_ipc_end(&c, (uint32_t)r[0], msg, cap, g_o2n_gate.ipc_trace);
    retry_check(&c, site, game_fp);
}

static void frame_svc_chain(const O2nGateFrame *f, uint64_t game_fp, uint64_t *at) {
    at[0] = caller_of(f);
    uint64_t fp = game_fp;
    for (uint32_t i = 1u; i < O2N_FW_DEPTH; i++) {
        if (!fp || (fp & 0xFu) != 0u || !o2n_gate_readable(fp, 16u)) {
            at[i] = 0u;
            continue;
        }
        const uint64_t *fr = (const uint64_t *)(uintptr_t)fp;
        at[i] = fr[1];
        if (fr[0] <= fp)
            fp = 0u;
        else
            fp = fr[0];
    }
}

static void frame_svc_time(O2nFrameWaits *w, uint32_t n, uint64_t ticks,
                           uint64_t x0, const O2nGateFrame *f, uint64_t game_fp) {
    uint32_t k = o2n_fw_kind(n);
    w->ticks[k] += ticks;
    w->calls[k]++;
    if (k == O2N_FW_SLEEP && ticks > __atomic_load_n(&w->sleep_longest, __ATOMIC_ACQUIRE)) {
        frame_svc_chain(f, game_fp, w->sleep_at);
        w->sleep_asked = (int64_t)x0;
        __atomic_store_n(&w->sleep_longest, ticks, __ATOMIC_RELEASE);
    }
    if (ticks > __atomic_load_n(&w->longest, __ATOMIC_ACQUIRE)) {
        frame_svc_chain(f, game_fp, w->longest_at);
        w->longest_svc = n;
        __atomic_store_n(&w->longest, ticks, __ATOMIC_RELEASE);
    }
}

static void dispatch(O2nGateFrame *f, uint64_t game_fp, const uint64_t *in) {
    uint32_t n = (uint32_t)f->num & 0xFFFFu;
    uint64_t *r = f->x;
    const char *note = NULL;

    __atomic_fetch_add(&g_o2n_gate_stats.svc_calls, 1u, __ATOMIC_RELAXED);
    if (n < 0x100u)
        __atomic_fetch_add(&g_o2n_gate_stats.svc_by_num[n], 1u, __ATOMIC_RELAXED);

    if (__atomic_load_n(&g_o2n_stop.reason, __ATOMIC_ACQUIRE) != O2N_STOP_NONE)
        o2n_gate_park();

    if (!allowed(n)) {
        O2N_ERR("svc 0x%x (%s) is not allowed", n, svc_name(n));
        o2n_gate_stop(O2N_STOP_BAD_SVC, n, 0u, 0u, site_of(f));
        o2n_gate_park();
    }

    if (g_o2n_gate.lazy)
        lazy_args(n, r);

    switch (n) {
    case 0x01u: {
        uint64_t want = r[1];
        if (want > (1ull << 40)) {
            r[0] = RC_INVALID_SIZE;
            r[1] = 0u;
            break;
        }
        if (g_o2n_gate.lazy) {
            if ((want & 0x1FFFFFull) != 0u) {
                r[0] = RC_INVALID_SIZE;
                r[1] = 0u;
                break;
            }
            if (want > g_o2n_gate.lazy_cap) {
                r[0] = RC_OUT_OF_MEMORY;
                r[1] = 0u;
                break;
            }
            __atomic_store_n(&g_o2n_commit.limit, want, __ATOMIC_RELEASE);
            note = "(lazy heap)";
            r[0] = 0u;
            r[1] = g_o2n_gate.lazy_base;
            break;
        }
        uint64_t base = game_heap_start();
        uint64_t target_end = base + want;
        for (int attempt = 0; attempt < 3; attempt++) {
            uint64_t start = raw_info(4u);
            r[0] = 0u;
            r[1] = target_end - start;
            o2n_svc_invoke(r, 0x01u);
            if ((uint32_t)r[0] != 0u)
                break;
            if (r[1] + (target_end - start) == target_end)
                break;
        }
        if ((uint32_t)r[0] == 0u) {
            MemoryInfo mi;
            if (r[1] > base || (want && !heap_usable(base, want, &mi)))
                r[0] = RC_OUT_OF_MEMORY;
            else
                r[1] = base;
        }
        break;
    }
    case 0x06u:
        o2n_svc_invoke(r, 0x06u);
        if ((uint32_t)r[0] == 0u)
            fix_meminfo((MemoryInfo *)(uintptr_t)in[0], in[2]);
        break;
    case 0x07u: {
        uint64_t site = site_of(f);
        char where[48];
        o2n_gate_describe(site, where, sizeof(where));
        O2N_INFO("game ExitProcess(%lu) at %s", (unsigned long)in[0], where);
        o2n_gate_log_backtrace(O2N_LOG_INFO, game_fp);
        o2n_gate_stop(O2N_STOP_EXIT, in[0], 0u, 0u, site);
        o2n_gate_park();
    }
    case 0x08u: {
        int32_t core = (int32_t)r[5];
        if (core >= 3)
            r[5] = (uint64_t)(int64_t)fold_core(core, (int32_t)in[4]);
        o2n_svc_invoke(r, 0x08u);
        __atomic_fetch_add(&g_o2n_gate_stats.threads_created, 1u, __ATOMIC_RELAXED);
        if ((uint32_t)r[0] == 0u) {
            uint32_t handle = (uint32_t)r[1];
            o2n_gate_note_thread(handle);
            if (core >= 3)
                vcore_set(handle, 1ull << core);
            if (core == -2) {
                Result crc = svcSetThreadCoreMask(handle, -3, APP_CORES);
                note = R_SUCCEEDED(crc) ? "(any core)" : "(any core refused)";
            }
        }
        break;
    }
    case 0x0Au:
        vcore_forget();
        o2n_svc_invoke(r, 0x0Au);
        break;
    case 0x0Bu:
        if ((int64_t)r[0] <= 0) {
            if (!__atomic_exchange_n(&g_yield_told, true, __ATOMIC_RELAXED))
                O2N_INFO("svc SleepThread yield turned into %lu us sleep",
                         (unsigned long)(YIELD_SLEEP_NS / 1000ull));
            r[0] = YIELD_SLEEP_NS;
            __atomic_fetch_add(&g_o2n_gate_sleeps.yields, 1u, __ATOMIC_RELAXED);
        } else {
            __atomic_fetch_add(&g_o2n_gate_sleeps.sleeps, 1u, __ATOMIC_RELAXED);
            __atomic_fetch_add(&g_o2n_gate_sleeps.sleep_ns, r[0], __ATOMIC_RELAXED);
        }
        o2n_svc_invoke(r, 0x0Bu);
        break;
    case 0x0Du: {
        u64 tid = 0u;
        uint32_t at = O2N_GATE_MAX_THREADS;
        int32_t oldp = -1;
        if (R_SUCCEEDED(svcGetThreadId(&tid, (uint32_t)r[0]))) {
            at = thread_place(tid);
            if (at < O2N_GATE_MAX_THREADS) {
                oldp = __atomic_load_n(&g_thread_prio[at], __ATOMIC_RELAXED);
                __atomic_store_n(&g_thread_prio[at], (int32_t)r[1], __ATOMIC_RELAXED);
            }
        }
        o2n_svc_invoke(r, 0x0Du);
        if ((uint32_t)r[0] != 0u && at < O2N_GATE_MAX_THREADS)
            __atomic_store_n(&g_thread_prio[at], oldp, __ATOMIC_RELAXED);
        break;
    }
    case 0x0Fu: {
        int32_t core = (int32_t)r[1];
        uint64_t mask = r[2];
        if (core >= 3 || (mask >> 3) != 0u) {
            s32 prio = 0;
            (void)svcGetThreadPriority(&prio, (uint32_t)r[0]);
            uint64_t nm = fold_mask(mask, prio);
            int32_t nc = core >= 0 ? fold_core(core, prio) : core;
            if (nc >= 0)
                nm |= 1ull << nc;
            r[1] = (uint64_t)(int64_t)nc;
            r[2] = nm;
            o2n_svc_invoke(r, 0x0Fu);
            if ((uint32_t)r[0] == 0u)
                vcore_set((uint32_t)in[0], in[2]);
            break;
        }
        o2n_svc_invoke(r, 0x0Fu);
        if ((uint32_t)r[0] == 0u)
            vcore_set((uint32_t)in[0], in[2]);
        break;
    }
    case 0x10u: {
        o2n_svc_invoke(r, 0x10u);
        int32_t vc = vcore_get();
        if (vc >= 0)
            r[0] = (uint64_t)vc;
        break;
    }
    case 0x13u:
    case 0x51u:
        o2n_svc_invoke(r, n);
        if (n == 0x13u && (uint32_t)r[0] == 0u && in[2] == O2N_HID_SHMEM_SIZE) {
            uint64_t exp = 0u;
            (void)__atomic_compare_exchange_n(&g_o2n_hid_shmem, &exp, in[1], false,
                                              __ATOMIC_RELEASE, __ATOMIC_RELAXED);
        }
        if ((uint32_t)r[0] == RC_INVALID_MEMORY_REGION && in_untold_region(in[1], in[2])) {
            r[0] = RC_INVALID_CURRENT_MEMORY;
            if (__atomic_fetch_add(&g_untold_logged, 1u, __ATOMIC_RELAXED) < 4u) {
                O2N_INFO("svc 0x%x: remapped InvalidMemoryRegion in untold region 0x%lx+0x%lx to InvalidCurrentMemory",
                         n, (unsigned long)in[1], (unsigned long)in[2]);
            }
        }
        break;
    case 0x14u:
        if (in[1] != 0u && __atomic_load_n(&g_o2n_hid_shmem, __ATOMIC_RELAXED) == in[1])
            __atomic_store_n(&g_o2n_hid_shmem, 0u, __ATOMIC_RELEASE);
        o2n_svc_invoke(r, 0x14u);
        break;
    case 0x16u:
        if (o2n_ipc_release_alias((uint32_t)r[0])) {
            r[0] = 0u;
            break;
        }
        o2n_ipc_forget((uint32_t)r[0]);
        forget_thread((uint32_t)r[0]);
        o2n_svc_invoke(r, 0x16u);
        break;
    case 0x1Au:
        if (g_o2n_lock_spin_on && lock_spin(r)) {
            note = "(the lock was freed while the gate checked it)";
            break;
        }
        o2n_svc_invoke(r, 0x1Au);
        break;
    case 0x1Eu:
        o2n_svc_invoke(r, 0x1Eu);
        if (g_o2n_gate.scale_ticks)
            r[0] = scale_tick(r[0]);
        break;
    case 0x1Fu: {
        char name[16];
        copy_name(name, sizeof(name), in[1], 12u);
        bool is_sm = (o2n_strcmp(name, "sm:") == 0);
        uint32_t tries = 0u;
        for (;;) {
            o2n_memcpy(r, in, sizeof(uint64_t) * 8u);
            o2n_svc_invoke(r, 0x1Fu);
            if (!is_sm || (uint32_t)r[0] != 0x10801u || tries >= 200u)
                break;
            tries++;
            svcSleepThread(5000000);
        }
        if ((uint32_t)r[0] == 0u)
            o2n_ipc_name_handle((uint32_t)r[1], name);
        O2N_INFO("ConnectToNamedPort(\"%s\") -> 0x%x (handle 0x%x, waited %u ms)",
                 name, (unsigned)r[0], (unsigned)r[1], tries * 5u);
        break;
    }
    case 0x21u:
        send_request(r, 0x21u, (uint32_t)r[0], (void *)(uintptr_t)tls_base(),
                     0x100u, site_of(f), game_fp);
        break;
    case 0x22u:
        send_request(r, 0x22u, (uint32_t)r[2], (void *)(uintptr_t)r[0],
                     (size_t)r[1], site_of(f), game_fp);
        break;
    case 0x23u:
        if (g_o2n_gate.lazy)
            lazy_ipc(0x23u, 0u, (void *)(uintptr_t)r[1], (size_t)r[2], true);
        o2n_svc_invoke(r, 0x23u);
        note = "(async)";
        break;
    case 0x26u: {
        uint64_t reason = in[0], addr = in[1], size = in[2];
        uint64_t word = 0u;
        if (addr && size >= 4u && size <= 0x1000u && o2n_gate_readable(addr, size)) {
            word = (size >= 8u) ? o2n_rd64((const void *)(uintptr_t)addr)
                                : (uint64_t)o2n_rd32((const void *)(uintptr_t)addr);
        }
        if (reason & 0x80000000u) {
            O2N_INFO("game Break notification 0x%lx (word 0x%lx, size %lu)",
                     (unsigned long)reason, (unsigned long)word, (unsigned long)size);
            r[0] = 0u;
            break;
        }
        uint64_t site = site_of(f);
        char where[48];
        o2n_gate_describe(site, where, sizeof(where));
        O2N_ERR("game Break 0x%lx (word 0x%lx, size %lu) at %s",
                (unsigned long)reason, (unsigned long)word, (unsigned long)size, where);
        o2n_gate_log_backtrace(O2N_LOG_ERROR, game_fp);
        o2n_nvn_fault_report_wait(5000u);
        o2n_gate_stop(O2N_STOP_BREAK, reason, word, size, site);
        o2n_gate_park();
    }
    case 0x27u: {
        size_t len = (size_t)(in[1] < 200u ? in[1] : 200u);
        if (in[0] && len && o2n_gate_readable(in[0], len)) {
            const char *s = (const char *)(uintptr_t)in[0];
            while (len && (s[len - 1u] == '\n' || s[len - 1u] == '\r'))
                len--;
            O2N_INFO("game: %.*s", (int)len, s);
        }
        r[0] = 0u;
        break;
    }
    case 0x29u:
        svc_get_info(r, &note);
        log_memory_info(in, r, note);
        break;
    case 0x2Cu:
    case 0x2Du:
        phys_call(n, in, r, site_of(f));
        break;
    default:
        if (n >= 0x80u) {
            if (!__atomic_exchange_n(&g_unimpl_logged[n - 0x80u], 1u, __ATOMIC_RELAXED))
                O2N_ERR("svc 0x%x is not implemented", n);
            r[0] = RC_NOT_IMPLEMENTED;
        } else {
            o2n_svc_invoke(r, n);
        }
        break;
    }

    if (g_o2n_gate.lazy)
        lazy_check(n, in, r);
    trace(n, in, r, site_of(f), note);
}

void o2n_gate_dispatch(O2nGateFrame *f, uint64_t game_fp) {
    uint32_t n = (uint32_t)f->num & 0xFFFFu;
    uint64_t in[8];
    o2n_memcpy(in, f->x, sizeof(in));

    bool track = g_o2n_gate.lazy && n != 0x0Au && n != 0x28u;
    Inflight *e = track ? inflight_claim(n, in) : NULL;

    uint64_t tls = tls_base();
    O2nFrameWaits *tw = NULL;
    if (tls == __atomic_load_n(&g_o2n_frame_tls, __ATOMIC_RELAXED))
        tw = &g_o2n_frame_waits;
    else if (tls == __atomic_load_n(&g_o2n_feed_tls, __ATOMIC_RELAXED))
        tw = &g_o2n_feed_waits;

    uint64_t t0 = tw ? armGetSystemTick() : 0u;
    dispatch(f, game_fp, in);
    if (tw)
        frame_svc_time(tw, n, armGetSystemTick() - t0, in[0], f, game_fp);
    if (track)
        inflight_release(e);
}
