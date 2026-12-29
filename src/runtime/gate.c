/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/*
 * The SVC gate: every svc instruction of the game ends up here, on the game's
 * own thread and stack (gate_asm.s). Most calls go to the kernel as they are;
 * the others are changed or answered so that a Switch 2 title sees what it
 * expects on this console.
 *
 * Game thread rules: raw SVCs, atomics and the runtime's own helpers only. No
 * newlib, no libnx thread state, and no FP or SIMD register: the file is built
 * with -mgeneral-regs-only, as the game's values are still in them.
 */

#include "o2n/gate.h"

#include <switch/types.h>
#include <switch/arm/counter.h>
#include <switch/arm/tls.h>
#include <switch/kernel/svc.h>
#include <switch/result.h>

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

#include "gate_share3.h"
#include "gate_threads.h"

#define LU(x) ((unsigned long)(x))

/* Kernel results. */
#define RC_NOT_IMPLEMENTED 0x4201u
#define RC_OUT_OF_SESSIONS 0x10801u
#define RC_INVALID_SIZE 0xCA01u
#define RC_INVALID_ADDRESS 0xCC01u
#define RC_OUT_OF_MEMORY 0xD001u
#define RC_CURRENT_MEMORY 0xD401u /* the range is in use, or not as asked */
#define RC_MEMORY_REGION 0xDC01u
#define RC_INVALID_POINTER 0xE601u
#define RC_RECEIVE_LIST 0x20401u

/* GetInfo ids. */
enum {
    INFO_CORES = 0,
    INFO_ALIAS_ADDR = 2,
    INFO_ALIAS_SIZE = 3,
    INFO_HEAP_ADDR = 4,
    INFO_HEAP_SIZE = 5,
    INFO_TOTAL = 6,
    INFO_USED = 7,
    INFO_IDLE_TICKS = 10,
    INFO_TOTAL_APP = 21, /* without the system resource */
    INFO_USED_APP = 22,
    INFO_THREAD_TICKS = 25,
};

/* Memory states the game must not see, or sees instead. */
#define STATE_CODE 0x03u
#define STATE_CODE_DATA 0x04u
#define STATE_INACCESSIBLE 0x10u

/* Added to the used memory the game is told. It sizes its heap as "free minus
   1 MiB", and the runtime needs room for its own allocations. */
#define HEAP_HEADROOM (8ull << 20)

/* What the rest of the runtime reads of the gate. A new run starts
   with the first three cleared (reset, below); the others only grow or are set once. */
O2nGateConfig g_o2n_gate;
O2nStopInfo g_o2n_stop;
O2nGateStats g_o2n_gate_stats;
static O2nGateSleeps g_sleeps;
O2nGatePhys g_o2n_gate_phys;
O2nTimedThread g_o2n_frame, g_o2n_feed;
O2nLockSpin g_o2n_lock_spin;
uint64_t g_o2n_hid_shmem;
O2nGateModule g_o2n_self = {.name = "o2n"};

static uint32_t count_one(uint32_t *n)
{
    return __atomic_fetch_add(n, 1, __ATOMIC_RELAXED);
}

static void add64(uint64_t *n, uint64_t by)
{
    __atomic_fetch_add(n, by, __ATOMIC_RELAXED);
}

static uint64_t get64(const uint64_t *n)
{
    return __atomic_load_n(n, __ATOMIC_RELAXED);
}

/* The most there was: never goes down. */
static void raise64(uint64_t *most, uint64_t to)
{
    uint64_t seen = get64(most);
    while (seen < to && !__atomic_compare_exchange_n(most, &seen, to, true, __ATOMIC_RELAXED,
                                                     __ATOMIC_RELAXED)) {
    }
}

static uint64_t tls_base(void)
{
    return (uint64_t)(uintptr_t)armGetTls();
}

/* ---- Names ---- */

static const char *const k_svc_names[] = {
    "?", "SetHeapSize", "SetMemoryPermission", "SetMemoryAttribute", "MapMemory", "UnmapMemory",
    "QueryMemory", "ExitProcess",
    /* 0x08 */
    "CreateThread", "StartThread", "ExitThread", "SleepThread", "GetThreadPriority",
    "SetThreadPriority", "GetThreadCoreMask", "SetThreadCoreMask",
    /* 0x10 */
    "GetCurrentProcessorNumber", "SignalEvent", "ClearEvent", "MapSharedMemory",
    "UnmapSharedMemory", "CreateTransferMemory", "CloseHandle", "ResetSignal",
    /* 0x18 */
    "WaitSynchronization", "CancelSynchronization", "ArbitrateLock", "ArbitrateUnlock",
    "WaitProcessWideKeyAtomic", "SignalProcessWideKey", "GetSystemTick", "ConnectToNamedPort",
    /* 0x20 */
    "SendSyncRequestLight", "SendSyncRequest", "SendSyncRequestWithUserBuffer",
    "SendAsyncRequestWithUserBuffer", "GetProcessId", "GetThreadId", "Break", "OutputDebugString",
    /* 0x28 */
    "ReturnFromException", "GetInfo", "FlushEntireDataCache", "FlushDataCache",
    "MapPhysicalMemory", "UnmapPhysicalMemory", "GetDebugFutureThreadInfo", "GetLastThreadInfo",
    /* 0x30 */
    "GetResourceLimitLimitValue", "GetResourceLimitCurrentValue", "SetThreadActivity",
    "GetThreadContext3", "WaitForAddress", "SignalToAddress", "SynchronizePreemptionState",
};
_Static_assert(O2N_ARRAY_SIZE(k_svc_names) == 0x37, "one name for each SVC up to 0x36");

const char *o2n_gate_svc_name(uint32_t n)
{
    return n < O2N_ARRAY_SIZE(k_svc_names) ? k_svc_names[n] : "?";
}

/* An entry of ro.c's that is being changed has end 0, which no address is below. */
static bool describe_in(const O2nGateModule *m, uint32_t n, uint64_t addr, char *out,
                        unsigned size)
{
    for (; n; n--, m++) {
        if (addr >= m->end || addr < m->start) {
            continue;
        }
        o2n_snprintf(out, size, "%s+0x%lx", m->name, LU(addr - m->start));
        return true;
    }
    return false;
}

void o2n_gate_describe(uint64_t addr, char *out, unsigned outsz)
{
    const O2nGateConfig *const g = &g_o2n_gate;
    const O2nGateModule cave = {"cave", g->cave_start, g->cave_end};
    if (!describe_in(&g_o2n_self, 1, addr, out, outsz) &&
        !describe_in(g->modules, g->module_count, addr, out, outsz) &&
        !describe_in(&cave, 1, addr, out, outsz) &&
        !describe_in(g->hidden, g->hidden_count, addr, out, outsz)) {
        o2n_snprintf(out, outsz, "0x%lx", LU(addr));
    }
}

/* The name of an address, for a log line. */
typedef struct {
    char text[48];
} Place;

static Place place_of(uint64_t addr)
{
    Place p;
    o2n_gate_describe(addr, p.text, sizeof(p.text));
    return p;
}

/* ---- Memory the game's addresses name ---- */

/* The kernel's block with that address, and where it ends. 0: the kernel does not say, or
   what it says does not lead past the address. */
static uint64_t block_at(uint64_t addr, MemoryInfo *block)
{
    u32 page;
    if (R_FAILED(svcQueryMemory(block, &page, addr))) {
        return 0;
    }
    const uint64_t end = block->addr + block->size;
    return end > addr ? end : 0;
}

/* Whether all of the range is mapped with at least these permissions. An empty range is
   not, nor is one past the end of the address space. */
static bool range_allows(uint64_t addr, uint64_t size, u32 needed)
{
    const uint64_t end = addr + size;
    bool all = end > addr;
    while (all && addr < end) {
        MemoryInfo block;
        const uint64_t next = block_at(addr, &block);
        all = next && block.type != MemType_Unmapped && !(needed & ~block.perm);
        addr = next;
    }
    return all;
}

bool o2n_gate_readable(uint64_t addr, uint64_t size)
{
    return range_allows(addr, size, Perm_R);
}

bool o2n_gate_writable(uint64_t addr, uint64_t size)
{
    return range_allows(addr, size, Perm_Rw);
}

/* One step out of a frame chain: the return address, and *fp the next frame
   (0 at the end). */
static bool frame_step(uint64_t *fp, uint64_t *ret)
{
    if (!*fp || (*fp & 0xF) || !o2n_gate_readable(*fp, 16)) {
        *fp = 0;
        return false;
    }
    const volatile uint64_t *frame = (const volatile uint64_t *)(uintptr_t)*fp;
    const uint64_t next = frame[0];
    *ret = frame[1];
    *fp = next > *fp ? next : 0;
    return true;
}

void o2n_gate_log_backtrace(int level, uint64_t fp)
{
    uint64_t ret;
    for (int depth = 0; depth < 12 && frame_step(&fp, &ret); depth++) {
        o2n_log(level, "  #%-2d %s", depth, place_of(ret).text);
    }
}

/* ---- Stopping the game ---- */

static uint32_t g_stop_claimed;

/* The first reason stays: true for the one that may write it down. */
static bool stop_claim(void)
{
    return !__atomic_exchange_n(&g_stop_claimed, 1, __ATOMIC_ACQ_REL);
}

/* For the one with the claim, the text being there. Readers wait for the reason, so it
   is stored last. */
static void stop_note(int reason, uint64_t code, uint64_t arg0, uint64_t arg1, uint64_t site)
{
    O2nStopInfo *const s = &g_o2n_stop;
    u64 self = 0;
    svcGetThreadId(&self, CUR_THREAD_HANDLE);
    s->thread_id = self;
    s->code = code;
    s->arg0 = arg0;
    s->arg1 = arg1;
    s->site = site;
    __atomic_store_n(&s->reason, reason, __ATOMIC_RELEASE);
}

void o2n_gate_stop(int reason, uint64_t code, uint64_t arg0, uint64_t arg1, uint64_t site)
{
    if (stop_claim()) {
        stop_note(reason, code, arg0, arg1, site);
    }
}

void o2n_gate_stop_what(int reason, uint64_t code, uint64_t arg0, uint64_t site,
                        const char *what)
{
    if (stop_claim()) {
        o2n_strlcpy(g_o2n_stop.what, what ? what : "", sizeof(g_o2n_stop.what));
        stop_note(reason, code, arg0, 0, site);
    }
}

_Noreturn void o2n_gate_park(void)
{
    const s64 long_time = 1000000000000000000ll; /* 31 years */
    while (true) {
        svcSleepThread(long_time);
    }
}

static _Noreturn void stop_and_park(int reason, uint64_t code, uint64_t arg0, uint64_t arg1,
                                    uint64_t site)
{
    o2n_gate_stop(reason, code, arg0, arg1, site);
    o2n_gate_park();
}

/* Where the module's entry function returns to (gate_asm.s), which a game's never does by
   itself. */
_Noreturn void o2n_gate_on_return(void)
{
    O2N_ERR("the game's entry function returned");
    stop_and_park(O2N_STOP_RETURNED, 0, 0, 0, 0);
}

/* ---- The game's threads (gate_threads.h) ---- */

void o2n_gate_note_thread(uint32_t handle)
{
    if (handle) {
        threads_note(handle);
    }
}

int32_t o2n_gate_own_priority(uint64_t *tid)
{
    return threads_given_self(tid);
}

uint32_t o2n_gate_threads(uint32_t *out, uint32_t max)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < O2N_GATE_MAX_THREADS && n < max; i++) {
        const uint32_t h = __atomic_load_n(&g_thread[i].handle, __ATOMIC_ACQUIRE);
        if (h) {
            out[n++] = h;
        }
    }
    return n;
}

/* The runtime's own threads, for the load figures. */
static struct {
    const char *name;
    uint32_t handle;
} g_own[O2N_GATE_OWN_MAX];

void o2n_gate_note_own_thread(const char *name, uint32_t handle)
{
    static uint32_t used;
    const uint32_t i = __atomic_fetch_add(&used, 1, __ATOMIC_ACQ_REL);
    if (handle && i < O2N_GATE_OWN_MAX) {
        g_own[i].name = name;
        __atomic_store_n(&g_own[i].handle, handle, __ATOMIC_RELEASE);
    }
}

uint32_t o2n_gate_own_threads(const char **names, uint32_t *handles, uint32_t max)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < O2N_GATE_OWN_MAX && n < max; i++) {
        const uint32_t h = __atomic_load_n(&g_own[i].handle, __ATOMIC_ACQUIRE);
        if (h) {
            names[n] = g_own[i].name;
            handles[n++] = h;
        }
    }
    return n;
}

/* ---- Cores ----
   An application here has cores 0 to 2; the game also names 3 and up. Those
   fold onto 0 to 2 (n % 3), which keeps a pool with one worker a core spread
   evenly. A thread at the main thread's priority or above that would land on
   its core goes to one of the other two: there it would keep the main thread
   from running.

   fourth_core (o2n/config.h) gives the game's core 3 the console's, where
   Horizon runs its services and the title's NPDM lets it. Cores 4 and up still
   fold. Five workers folded onto three cores would share cores 1 and 2. */

#define APP_CORES GAME_CORES

static uint64_t bit(uint32_t n)
{
    return 1ull << n;
}

static uint64_t cores_beside_main(void)
{
    const uint64_t others = APP_CORES & ~bit((uint32_t)g_o2n_gate.main_core);
    return others ? others : APP_CORES;
}

/* prio below 0: not known. */
static bool rivals_main(int32_t prio)
{
    return prio >= 0 && prio <= g_o2n_gate.main_prio;
}

static int32_t fold_core(int32_t core, int32_t prio)
{
    if (core < 3 || (core == 3 && g_o2n_gate.core3)) { /* real, or below 0: a special value */
        return core;
    }
    if (core % 3 != g_o2n_gate.main_core || !rivals_main(prio)) {
        return core % 3;
    }
    uint64_t others = cores_beside_main();
    for (uint32_t skip = (uint32_t)(core / 3 - 1) % (uint32_t)__builtin_popcountll(others); skip;
         skip--) {
        others &= others - 1;
    }
    return __builtin_ctzll(others);
}

/* Every core of the mask the process does not have goes to its number modulo
   3, as in fold_core, but for all of them at once: each step brings the bits
   half as far down as the step before. */
static uint64_t fold_mask(uint64_t mask, int32_t prio)
{
    const uint64_t real = mask & (APP_CORES | (g_o2n_gate.core3 ? bit(3) : 0));
    uint64_t folded = mask & ~real;
    for (uint32_t cores = 3 * 16; cores >= 3; cores /= 2) {
        folded |= folded >> cores;
    }
    folded &= APP_CORES;
    const uint64_t main = bit((uint32_t)g_o2n_gate.main_core);
    if ((folded & ~real & main) && rivals_main(prio)) {
        folded = (folded ^ main) | cores_beside_main();
    }
    return real | folded;
}

/* GetCurrentProcessorNumber gives a thread pinned to one of cores 3 and up the
   core it asked for: the game keeps data per core by that number, without a
   lock between threads it put on different ones. A thread stays in the list
   until it ends. */
static struct {
    struct {
        uint64_t tid; /* 0: free again */
        int32_t core; /* -1: not pinned there any more */
    } at[256];
    uint32_t n;
    O2nSpin writer;
} g_pinned;
/* The ids of recent callers, to save a GetThreadId a call. A TLS address picks
   the entry, and stands in its upper half: (address >> 9) << 32 | id. */
static uint64_t g_vcore_tid[64];

static uint64_t *tid_entry(uint64_t tls_key)
{
    return &g_vcore_tid[tls_key % O2N_ARRAY_SIZE(g_vcore_tid)];
}

static bool tid_recall(uint64_t tls_key, u64 *tid)
{
    const uint64_t e = __atomic_load_n(tid_entry(tls_key), __ATOMIC_RELAXED);
    *tid = (uint32_t)e;
    return e >> 32 == tls_key;
}

/* Not kept if one of the two does not fit in its half. */
static void tid_keep(uint64_t tls_key, uint64_t tid)
{
    if (tls_key <= UINT32_MAX && tid <= UINT32_MAX) {
        __atomic_store_n(tid_entry(tls_key), tls_key << 32 | tid, __ATOMIC_RELAXED);
    }
}

/* A thread that ends takes its id out, as a new one may get the same TLS.
   Another thread's, stored there in the meantime, stays. */
static void tid_drop(uint64_t tls_key)
{
    u64 tid;
    if (tid_recall(tls_key, &tid)) {
        uint64_t mine = tls_key << 32 | tid;
        __atomic_compare_exchange_n(tid_entry(tls_key), &mine, 0, false, __ATOMIC_RELAXED,
                                    __ATOMIC_RELAXED);
    }
}

/* Its place among the first n, or n. */
static uint32_t pinned_place(uint64_t tid, uint32_t n)
{
    uint32_t i = 0;
    while (i < n && __atomic_load_n(&g_pinned.at[i].tid, __ATOMIC_ACQUIRE) != tid) {
        i++;
    }
    return i;
}

/* Pinned: to one core alone, and one that is not real. */
static int32_t pinned_core(uint64_t mask)
{
    const bool one = !(mask & (mask - 1));
    return one && mask > APP_CORES ? __builtin_ctzll(mask) : -1;
}

/* What the game asked for, once the kernel has agreed. With the list full a new thread
   counts as not pinned. */
static void pinned_note(uint32_t thread, uint64_t mask)
{
    const int32_t core = pinned_core(mask);
    u64 tid = 0;
    if (R_FAILED(svcGetThreadId(&tid, thread))) {
        return;
    }
    o2n_spin_lock(&g_pinned.writer);
    const uint32_t n = g_pinned.n, i = pinned_place(tid, n);
    const uint32_t to = i < n || core < 0 ? i : pinned_place(0, n);
    const bool full = core >= 0 && to >= O2N_ARRAY_SIZE(g_pinned.at);
    if (to < n || (core >= 0 && !full)) {
        /* In this order for readers without the lock. */
        __atomic_store_n(&g_pinned.at[to].core, core, __ATOMIC_RELAXED);
        __atomic_store_n(&g_pinned.at[to].tid, tid, __ATOMIC_RELEASE);
        if (to == n) {
            __atomic_store_n(&g_pinned.n, n + 1, __ATOMIC_RELEASE);
        }
    }
    o2n_spin_unlock(&g_pinned.writer);
    static uint32_t told;
    if (full && !count_one(&told)) {
        O2N_ERR("game threads: more than %u at one time on cores the console does not have; "
                "thread %lu gets the number of the core it runs on",
                (unsigned)O2N_ARRAY_SIZE(g_pinned.at), LU(tid));
    }
}

/* The calling thread ends: ids are not used again, so its place would be lost. */
static void pinned_leave(void)
{
    u64 tid = 0;
    if (!__atomic_load_n(&g_pinned.n, __ATOMIC_ACQUIRE) ||
        R_FAILED(svcGetThreadId(&tid, CUR_THREAD_HANDLE))) {
        return;
    }
    o2n_spin_lock(&g_pinned.writer);
    const uint32_t n = g_pinned.n, i = pinned_place(tid, n);
    if (i < n) {
        __atomic_store_n(&g_pinned.at[i].core, -1, __ATOMIC_RELAXED);
        __atomic_store_n(&g_pinned.at[i].tid, 0, __ATOMIC_RELEASE);
    }
    o2n_spin_unlock(&g_pinned.writer);
}

int32_t o2n_gate_vcore_of(uint64_t tid)
{
    const uint32_t n = __atomic_load_n(&g_pinned.n, __ATOMIC_ACQUIRE), i = pinned_place(tid, n);
    return i < n ? __atomic_load_n(&g_pinned.at[i].core, __ATOMIC_RELAXED) : -1;
}

static int32_t vcore_here(void)
{
    if (!__atomic_load_n(&g_pinned.n, __ATOMIC_ACQUIRE)) {
        return -1; /* no thread is pinned up there */
    }
    const uint64_t tls_key = tls_base() >> 9;
    u64 tid;
    if (!tid_recall(tls_key, &tid)) {
        if (R_FAILED(svcGetThreadId(&tid, CUR_THREAD_HANDLE))) {
            return -1;
        }
        tid_keep(tls_key, tid);
    }
    return o2n_gate_vcore_of(tid);
}

/* ---- What the kernel says ---- */

/* A call of our own, with x1 and x2 and zero in the other registers. Its result; what
   came back in x1 goes to *value. */
static uint32_t ask_kernel(uint32_t svc, uint64_t x1, uint64_t x2, uint64_t *value)
{
    uint64_t r[8];
    o2n_memset(r, 0, sizeof(r)); /* no initializer: that may call newlib's memset */
    r[1] = x1;
    r[2] = x2;
    o2n_svc_invoke(r, svc);
    *value = r[1];
    return (uint32_t)r[0];
}

/* GetInfo as the game would ask it. */
static uint32_t kernel_info(uint32_t id, uint64_t handle, uint64_t *value)
{
    return ask_kernel(0x29, id, handle, value);
}

static uint64_t less(uint64_t a, uint64_t b)
{
    return a > b ? a - b : 0;
}

/* By n, but not below 0. */
static void lower64(uint64_t *v, uint64_t n)
{
    uint64_t have = get64(v), left;
    do {
        left = less(have, n);
    } while (!__atomic_compare_exchange_n(v, &have, left, true, __ATOMIC_RELAXED,
                                          __ATOMIC_RELAXED));
}

/* Of this process, without the memory the runtime took for itself. 0 if the
   kernel does not answer. */
static uint64_t own_info(uint32_t id)
{
    uint64_t v;
    if (kernel_info(id, CUR_PROCESS_HANDLE, &v)) {
        return 0;
    }
    return id == INFO_USED || id == INFO_USED_APP ? less(v, g_o2n_gate.own_bytes) : v;
}

static uint64_t free_mib(void)
{
    const uint64_t total = own_info(INFO_TOTAL);
    return less(total, own_info(INFO_USED)) >> 20;
}

/* Where the game's heap starts without lazy memory. */
static uint64_t game_heap_start(void)
{
    return g_o2n_gate.heap_base + g_o2n_gate.heap_reserve;
}

void o2n_gate_lazy_setup(uint64_t base, uint64_t b, uint64_t cap, uint64_t heap,
                         uint64_t alias)
{
    O2nGateConfig *g = &g_o2n_gate;
    g->lazy_base = base;
    g->lazy_b = b;
    g->lazy_cap = cap;
    g->lazy_alias = alias;
    g->lazy_heap = heap;
    g->lazy_used7 = own_info(INFO_USED) + HEAP_HEADROOM;
    g->lazy_used22 = own_info(INFO_USED_APP) + HEAP_HEADROOM;
    __atomic_store_n(&g->lazy, true, __ATOMIC_RELEASE);
}

/* ---- What the game is told of its memory ---- */

static void set_block(MemoryInfo *mi, uint64_t start, uint64_t end, u32 type, u32 perm)
{
    mi->addr = start;
    mi->size = end - start;
    mi->type = type;
    mi->attr = 0;
    mi->perm = perm;
    mi->ipc_refcount = 0;
    mi->device_refcount = 0;
}

/* The lazy heap: all of it up to its size is heap memory, mapped or not, and
   the rest of its range cannot be used. A free block below ends where the
   range starts. True if addr is in the range. */
static bool tell_lazy(MemoryInfo *mi, uint64_t addr)
{
    const uint64_t start = g_o2n_gate.lazy_base, end = start + g_o2n_gate.lazy_cap;
    const uint64_t top = start + __atomic_load_n(&g_o2n_commit.limit, __ATOMIC_ACQUIRE);
    const uint64_t block_end = mi->addr + mi->size;
    if (addr < start || addr >= end) {
        if (addr < start && block_end > start) {
            mi->size = start - mi->addr;
        }
        return false;
    }
    if (addr >= top) {
        set_block(mi, top, end, STATE_INACCESSIBLE, Perm_None);
        return true;
    }
    const uint64_t lo = mi->addr > start ? mi->addr : start, hi = block_end < top ? block_end : top;
    if (mi->type == MemType_Unmapped) {
        set_block(mi, lo, hi, MemType_Heap, Perm_Rw);
        return true;
    }
    mi->addr = lo;
    mi->size = hi - lo;
    /* Heap made of code-memory aliases (o2n/heapalias.h). A chunk that is just
       being shown is still static and has no permission: it is told as it will
       be. The mutable kind keeps its own, as the game may have changed it. */
    if (mi->type == MemType_ModuleCodeStatic && mi->perm == Perm_None) {
        mi->perm = Perm_Rw;
    }
    if (mi->type == MemType_ModuleCodeStatic || mi->type == MemType_ModuleCodeMutable) {
        mi->type = MemType_Heap;
    }
    return true;
}

/* Takes the hidden ranges out of the block mi around addr: the kernel merges
   heap blocks, so one can run into a hidden range on either side. An address
   in such a range gets the range, as a block nothing can be done with. */
static void tell_hidden(MemoryInfo *mi, uint64_t addr)
{
    uint64_t start = mi->addr, end = start + mi->size;
    for (uint32_t i = 0; i < g_o2n_gate.hidden_count; i++) {
        const O2nGateModule *const h = &g_o2n_gate.hidden[i];
        if (h->end <= addr) {
            start = start < h->end ? h->end : start;
        } else if (h->start > addr) {
            end = end > h->start ? h->start : end;
        } else {
            set_block(mi, h->start, h->end, STATE_INACCESSIBLE, Perm_None);
            return;
        }
    }
    mi->addr = start;
    mi->size = end - start;
}

/* The game's modules were loaded as an NRO's are; it expects a program's. */
static u32 program_type(u32 type)
{
    switch (type) {
    case MemType_ModuleCodeStatic:
        return STATE_CODE;
    case MemType_ModuleCodeMutable:
        return STATE_CODE_DATA;
    default:
        return type;
    }
}

static void tell_memory(MemoryInfo *mi, uint64_t addr)
{
    const O2nGateConfig *const g = &g_o2n_gate;
    if (g->lazy && tell_lazy(mi, addr)) {
        return;
    }
    tell_hidden(mi, addr);
    if (addr >= g->modules_start && addr < g->modules_end) {
        mi->type = program_type(mi->type);
    }
}

/* Whether the range touches the kernel's heap or alias region. The game is
   told other ones (get_info), so parts of them look free to it. */
static bool in_untold_region(uint64_t addr, uint64_t size)
{
    for (uint32_t id = INFO_ALIAS_ADDR; id <= INFO_HEAP_ADDR; id += 2) {
        const uint64_t start = own_info(id), len = own_info(id + 1);
        if (len && addr < start + len && start < addr + size) {
            return true;
        }
    }
    return false;
}

/* 19.2 MHz to the 31.25 MHz of the game's console, exact for 48 years. */
static uint64_t scale_tick(uint64_t t)
{
    return t / 384 * 625 + t % 384 * 625 / 384;
}

/* ---- Memory the kernel is handed ----
   The kernel answers an SVC argument in unmapped memory with an error, not
   with a fault, so lazy memory and memory given back are mapped again before
   the call. The table names each SVC's memory arguments: the register with the
   address, the one with the size (FIXED: none) and that size's unit. */

#define FIXED 0xFF
typedef struct {
    uint8_t addr;
    uint8_t size;
    uint16_t unit; /* 0: no argument */
} MemArg;

#define TRACKED_SVCS 0x80u
static const MemArg k_mem_args[TRACKED_SVCS][2] = {
    [0x02] = {{0, 1, 1}},                /* SetMemoryPermission(addr, size, perm) */
    [0x03] = {{0, 1, 1}},                /* SetMemoryAttribute(addr, size, mask, attr) */
    [0x04] = {{1, 2, 1}},                /* MapMemory(dst, src, size) */
    [0x06] = {{0, FIXED, 0x28}},         /* QueryMemory(info, -, addr) */
    [0x15] = {{1, 2, 1}},                /* CreateTransferMemory(-, addr, size, perm) */
    [0x18] = {{1, 2, 4}},                /* WaitSynchronization(-, handles, count, ns) */
    [0x1A] = {{1, FIXED, 4}},            /* ArbitrateLock(owner, addr, tag) */
    [0x1B] = {{0, FIXED, 4}},            /* ArbitrateUnlock(addr) */
    [0x1C] = {{0, FIXED, 4}, {1, FIXED, 4}}, /* WaitProcessWideKeyAtomic(addr, key, tag, ns) */
    [0x1D] = {{0, FIXED, 4}},            /* SignalProcessWideKey(key, count) */
    [0x2B] = {{0, 1, 1}},                /* FlushDataCache(addr, size) */
    [0x33] = {{0, FIXED, 0x320}},        /* GetThreadContext3(out, thread) */
    [0x34] = {{0, FIXED, 4}},            /* WaitForAddress(addr, type, value, ns) */
    [0x35] = {{0, FIXED, 4}},            /* SignalToAddress(addr, type, value, count) */
    [0x43] = {{1, 2, 4}},                /* ReplyAndReceive(-, handles, count, target, ns) */
    [0x44] = {{1, 2, 1}, {3, 4, 4}},     /* the same with (-, buffer, size, handles, count, ..) */
    [0x4B] = {{1, 2, 1}},                /* CreateCodeMemory(-, addr, size) */
    [0x5D] = {{1, 2, 1}},                /* Flush, Store and InvalidateProcessDataCache */
    [0x5E] = {{1, 2, 1}},                /*   (process, addr, size) */
    [0x5F] = {{1, 2, 1}},
    [0x65] = {{1, 2, 8}},                /* GetProcessList(-, ids, most) */
    [0x66] = {{1, 2, 8}},                /* GetThreadList(-, ids, most, debug) */
};

static uint64_t arg_size(const MemArg *a, const uint64_t *r)
{
    return a->size == FIXED ? a->unit : r[a->size] * a->unit;
}

/* A range to map, and one try at it. */
typedef struct {
    uint64_t addr, size;
    uint64_t failed_at; /* the chunk, where the try tells */
} MapJob;
typedef uint32_t (*MapTry)(MapJob *job);

/* A try that fails for want of memory waits for a reclaim pass, as the
   exception entry does. This thread's in-flight slot keeps the pass off its
   arguments. */
static uint32_t map_with_patience(MapTry once, MapJob *job)
{
    O2nOomPatience patience = {0};
    uint32_t rc;
    do {
        rc = once(job);
    } while (o2n_commit_rc_waits(rc) && o2n_commit_oom_again(&patience));
    return rc;
}

static uint32_t try_given_back(MapJob *job)
{
    return o2n_gb_back(&g_o2n_gb, job->addr, job->size);
}

static uint32_t try_lazy(MapJob *job)
{
    const O2nCommitTry t = o2n_commit_try_range(&g_o2n_commit, job->addr, job->size);
    job->failed_at = t.rc ? t.chunk : job->failed_at;
    return t.rc;
}

/* What a GPU-only pool or a reclaim gave back in the range. */
static uint32_t map_given_back(uint64_t addr, uint64_t size, uint32_t svc)
{
    static uint32_t failures;
    MapJob job = {addr, size, 0};
    if (!size || !__atomic_load_n(&g_o2n_gb.bits, __ATOMIC_ACQUIRE)) { /* never set up */
        return 0;
    }
    const uint32_t rc = map_with_patience(try_given_back, &job);
    if (rc && !count_one(&failures)) {
        O2N_ERR("game memory: [0x%lx, +0x%lx) was given back from a GPU-only pool, and mapping it "
                "again for svc 0x%x failed: 0x%x",
                LU(addr), LU(size), svc, rc);
    }
    return rc;
}

static uint32_t map_lazy(uint64_t addr, uint64_t size)
{
    MapJob job = {addr, size, 0};
    const uint32_t rc = map_with_patience(try_lazy, &job);
    if (rc) {
        o2n_commit_note_fail(&g_o2n_commit, (O2nCommitTry){job.failed_at, rc});
    }
    return rc;
}

uint32_t o2n_gate_commit(uint64_t addr, uint64_t size)
{
    const uint32_t rc = map_given_back(addr, size, 0);
    return rc || !size || !g_o2n_gate.lazy ? rc : map_lazy(addr, size);
}

/* Before an SVC: a failure is logged, and the kernel then refuses the call. */
static void map_for_svc(uint64_t addr, uint64_t size, uint32_t svc)
{
    static uint32_t told;
    (void)map_given_back(addr, size, svc);
    const uint32_t rc = map_lazy(addr, size);
    if (rc && !count_one(&told)) {
        O2N_ERR("lazy memory: could not map [0x%lx, +0x%lx) for svc 0x%x: 0x%x, with %lu MiB "
                "mapped by now",
                LU(addr), LU(size), svc, rc, LU(o2n_commit_bytes(&g_o2n_commit) >> 20));
    }
}

/* A service may use memory a request only points at, after it has answered:
   audout takes audio samples by an address inside a small buffer. So every
   word of a message or small buffer that is an address of the game's memory
   counts as naming the 256 KiB from its page on. */
#define POINTED_SPAN 0x40000u
#define POINTERS_IN 0x100u

/* In the memory the game maps itself, while reclaims give that back. Its range is set
   before the mark. */
static bool in_own_memory(uint64_t v)
{
    const O2nGiveback *gb = &g_o2n_gb;
    const bool on = __atomic_load_n(&gb->own, __ATOMIC_ACQUIRE) != 0;
    return on && v - gb->base < gb->size;
}

/* The words of a range that is looked through for addresses. */
typedef struct {
    uint64_t at, end;
} Words;

/* None if the range is not one to look in: too large, not aligned, unreadable. */
static Words words_in(uint64_t addr, uint64_t size)
{
    const bool fit = size && size <= POINTERS_IN && !(addr & 7) && o2n_gate_readable(addr, size);
    return (Words){addr, fit ? addr + size : addr};
}

/* Reads on to the next word that is an address of the game's own memory, or
   with lazy of the lazy heap; *page is the start of its page. */
static bool next_named(Words *w, bool lazy, uint64_t *page)
{
    while (w->end - w->at >= 8) {
        const uint64_t v = o2n_rd64((const void *)(uintptr_t)w->at);
        w->at += 8;
        if ((lazy && o2n_commit_inside(&g_o2n_commit, v)) || in_own_memory(v)) {
            *page = v & ~0xFFFull;
            return true;
        }
    }
    return false;
}

/* Maps again what reclaims gave back of the game's own memory at each address
   in the range; lazy memory a service touches is mapped by its own fault. */
static void map_pointed(uint64_t addr, uint64_t size, uint32_t svc)
{
    if (__atomic_load_n(&g_o2n_gb.own, __ATOMIC_ACQUIRE)) {
        uint64_t page;
        for (Words w = words_in(addr, size); next_named(&w, false, &page);) {
            (void)map_given_back(page, POINTED_SPAN, svc);
        }
    }
}

static void map_ipc_buffer(void *svc, uint64_t addr, uint64_t size)
{
    map_for_svc(addr, size, *(const uint32_t *)svc);
    map_pointed(addr, size, *(const uint32_t *)svc);
}

/* With lazy memory: a request's message, if the game gave a buffer of its own for it, and
   the buffers it names. session 0: unknown; else a file read into a buffer larger than
   the file is cut to what the file can fill, so that the rest is not mapped. */
static void map_for_ipc(uint32_t svc, uint32_t session, void *msg, size_t cap)
{
    const uint64_t at = (uint64_t)(uintptr_t)msg;
    if (!g_o2n_gate.lazy) {
        return;
    }
    if (svc != 0x21) { /* SendSyncRequest's is in the thread's own block */
        map_for_svc(at, cap, svc);
    }
    if (session) {
        (void)o2n_ipc_trim_file_read(session, msg, cap);
    }
    o2n_ipc_buffers(msg, cap, map_ipc_buffer, &svc);
    map_pointed(at, cap < POINTERS_IN ? cap : POINTERS_IN, svc);
}

/* An SVC failed with a memory result while an argument lies in memory that is
   not mapped: k_mem_args misses one. Told once for each SVC. */
static void check_unmapped(uint32_t n, const uint64_t *in, uint32_t rc)
{
    static uint32_t told[TRACKED_SVCS];
    if (rc != RC_CURRENT_MEMORY && rc != RC_INVALID_ADDRESS && rc != RC_INVALID_POINTER &&
        rc != RC_MEMORY_REGION && rc != RC_RECEIVE_LIST) {
        return;
    }
    for (int i = 0; i < 6; i++) {
        const bool given = in_own_memory(in[i]) && o2n_gb_is_out(&g_o2n_gb, in[i]);
        if (!given && (!o2n_commit_inside(&g_o2n_commit, in[i]) ||
                       o2n_commit_mapped(&g_o2n_commit, in[i]))) {
            continue;
        }
        if (n >= TRACKED_SVCS || count_one(&told[n])) {
            return;
        }
        if (given) {
            O2N_ERR("game memory: svc 0x%x (%s) returned 0x%x: x%d = 0x%lx points into a chunk "
                    "that own-memory reclaims took, and it was not put back before the call",
                    n, o2n_gate_svc_name(n), rc, i, LU(in[i]));
        } else {
            O2N_ERR("lazy memory: svc 0x%x (%s) returned 0x%x: x%d = 0x%lx points into a heap "
                    "chunk without memory, and none was put there before the call",
                    n, o2n_gate_svc_name(n), rc, i, LU(in[i]));
        }
        return;
    }
}

/* ---- SVCs in flight ----
   Each game thread's SVC and arguments while it is in the gate. A reclaim pass
   (reclaim.c) pauses the game's threads and leaves alone what these name: the
   kernel may still read or write it for a thread that waits in there, and the
   gate has mapped it for one that has not got there yet. */

/* A thread's call. The slot is its own while it has the owner, and a walk reads it only
   while it is whole. */
typedef struct {
    uint64_t owner; /* the thread's TLS address; 0: free */
    uint64_t in[8]; /* the registers as the game gave them */
    uint64_t kept, kept_size; /* o2n_gate_keep_buffer; size 0: nothing */
    uint32_t svc;
    uint32_t whole;
} Flight;

static Flight g_flight[O2N_GATE_MAX_THREADS];
static uint32_t g_flights_unknown; /* threads that found no slot */
static uint32_t g_refused_why;

/* Taken ones are passed over without an exchange, which would pull their line over. */
static bool flight_take(Flight *e, uint64_t tls)
{
    uint64_t owner = __atomic_load_n(&e->owner, __ATOMIC_RELAXED);
    return !owner && __atomic_compare_exchange_n(&e->owner, &owner, tls, false, __ATOMIC_ACQ_REL,
                                                 __ATOMIC_RELAXED);
}

static Flight *flight_begin(uint32_t svc, const uint64_t *in)
{
    const uint64_t tls = tls_base(), first = tls >> 9;
    for (uint32_t i = 0; i < O2N_GATE_MAX_THREADS; i++) {
        Flight *e = &g_flight[(first + i) % O2N_GATE_MAX_THREADS];
        if (flight_take(e, tls)) {
            e->svc = svc;
            e->kept_size = 0;
            o2n_memcpy(e->in, in, sizeof(e->in));
            __atomic_store_n(&e->whole, 1, __ATOMIC_RELEASE);
            return e;
        }
    }
    __atomic_fetch_add(&g_flights_unknown, 1, __ATOMIC_ACQ_REL);
    return NULL;
}

/* The mark goes before the owner: the next one's slot must not show this call. */
static void flight_end(Flight *e)
{
    if (!e) {
        __atomic_fetch_sub(&g_flights_unknown, 1, __ATOMIC_ACQ_REL);
        return;
    }
    __atomic_store_n(&e->whole, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&e->owner, 0, __ATOMIC_RELEASE);
}

/* A request that is answered here reads the SD card with the thread's own message
   buffer, so the game's message, and the name of its buffer with it, is gone from
   there before the kernel has filled that buffer. */
void o2n_gate_keep_buffer(uint64_t addr, uint64_t size)
{
    const uint64_t tls = tls_base(), first = tls >> 9;
    for (uint32_t i = 0; i < O2N_GATE_MAX_THREADS; i++) {
        Flight *e = &g_flight[(first + i) % O2N_GATE_MAX_THREADS];
        if (get64(&e->owner) == tls) {
            __atomic_store_n(&e->kept_size, 0, __ATOMIC_RELEASE);
            __atomic_store_n(&e->kept, addr, __ATOMIC_RELEASE);
            __atomic_store_n(&e->kept_size, size, __ATOMIC_RELEASE);
            return;
        }
    }
}

void o2n_gate_inflight_slots(uint32_t *taken, uint32_t *without)
{
    uint32_t n = 0;
    for (const Flight *e = g_flight; e < g_flight + O2N_GATE_MAX_THREADS; e++) {
        n += get64(&e->owner) != 0;
    }
    *taken = n;
    *without = __atomic_load_n(&g_flights_unknown, __ATOMIC_RELAXED);
}

uint32_t o2n_gate_inflight_why(void)
{
    return __atomic_load_n(&g_refused_why, __ATOMIC_ACQUIRE);
}

/* A range that a runtime thread will pass to the kernel next (image and bss
   for ldr:ro), under the names an SVC gives its arguments. While an entry is
   being changed its size is 0. */
static struct {
    uint64_t addr, size;
} g_hold[2];

void o2n_gate_hold(uint64_t a, uint64_t a_size, uint64_t b, uint64_t b_size)
{
    const uint64_t addr[2] = {a, b}, size[2] = {a_size, b_size};
    for (int i = 0; i < 2; i++) {
        __atomic_store_n(&g_hold[i].size, 0, __ATOMIC_RELEASE);
    }
    for (int i = 0; i < 2; i++) {
        __atomic_store_n(&g_hold[i].addr, addr[i], __ATOMIC_RELAXED);
    }
    for (int i = 0; i < 2; i++) {
        __atomic_store_n(&g_hold[i].size, size[i], __ATOMIC_RELEASE);
    }
}

/* Who hears of the ranges, and whose they are. */
typedef struct {
    O2nGateRangeFn fn;
    void *ctx;
    uint32_t svc;
    uint64_t owner;
} Walk;

static void walk_name(const Walk *w, uint32_t kind, uint64_t addr, uint64_t size)
{
    const O2nGateNamer who = {.svc = w->svc, .kind = kind, .owner = w->owner};
    w->fn(w->ctx, &who, addr, size);
}

static void walk_pointers(const Walk *w, uint64_t addr, uint64_t size)
{
    uint64_t page;
    for (Words words = words_in(addr, size); next_named(&words, true, &page);) {
        walk_name(w, O2N_GATE_NAMED_PTR, page, POINTED_SPAN);
    }
}

static void walk_buffer(void *ctx, uint64_t addr, uint64_t size)
{
    walk_name(ctx, O2N_GATE_NAMED_BUF, addr, size);
    walk_pointers(ctx, addr, size);
}

/* The register that holds the address of the SVC's message buffer, the next one
   its size. */
enum { MSG_IN_TLS = -1, NO_MSG = -2 };

static int message_reg(uint32_t svc)
{
    switch (svc) {
    case 0x21: /* SendSyncRequest */
    case 0x43: /* ReplyAndReceive */
        return MSG_IN_TLS;
    case 0x22: /* SendSyncRequestWithUserBuffer */
        return 0;
    case 0x23: /* SendAsyncRequestWithUserBuffer */
    case 0x44: /* ReplyAndReceiveWithUserBuffer */
        return 1;
    default:
        return NO_MSG;
    }
}

/* The buffers a message names, then the addresses in its own words. False if
   it cannot be read: the kernel holds a user buffer while the request runs. */
static bool walk_message(Walk *w, uint64_t msg, uint64_t cap)
{
    bool read = cap && cap <= 0x10000 && o2n_gate_readable(msg, cap);
    if (read) {
        read = o2n_ipc_buffers((const void *)(uintptr_t)msg, (size_t)cap, walk_buffer, w) >= 0;
    }
    if (read) {
        walk_pointers(w, msg, cap < POINTERS_IN ? cap : POINTERS_IN);
    }
    return read;
}

static bool walk_flight(Walk *w, const Flight *e)
{
    const uint64_t *r = e->in;
    const uint64_t kept = __atomic_load_n(&e->kept_size, __ATOMIC_ACQUIRE);
    w->svc = e->svc;
    if (kept) {
        walk_name(w, O2N_GATE_NAMED_BUF, get64(&e->kept), kept);
    }
    /* Map- and UnmapPhysicalMemory: what they change must not be given back
       meanwhile. Not in k_mem_args, or the gate would map it before the call. */
    if (e->svc == 0x2C || e->svc == 0x2D) {
        walk_name(w, O2N_GATE_NAMED_ARG, r[0], r[1]);
    }
    for (int i = 0; e->svc < TRACKED_SVCS && i < 2; i++) {
        const MemArg *a = &k_mem_args[e->svc][i];
        if (a->unit) {
            walk_name(w, O2N_GATE_NAMED_ARG, r[a->addr], arg_size(a, r));
        }
    }
    const int m = message_reg(e->svc);
    if (m < 0) {
        return m == NO_MSG || walk_message(w, w->owner, 0x100);
    }
    walk_name(w, O2N_GATE_NAMED_MSG, r[m], r[m + 1]);
    return walk_message(w, r[m], r[m + 1]);
}

/* With the game's threads paused: names every range to fn. False if one may
   be missing; the caller must then give nothing back. */
bool o2n_gate_inflight(O2nGateRangeFn fn, void *ctx)
{
    const uint32_t why =
        (__atomic_load_n(&g_flights_unknown, __ATOMIC_ACQUIRE) ? O2N_GATE_REFUSED_NO_SLOT : 0) |
        (__atomic_load_n(&g_threads_over, __ATOMIC_ACQUIRE) ? O2N_GATE_REFUSED_THREADS : 0);
    if (why) {
        __atomic_store_n(&g_refused_why, why, __ATOMIC_RELEASE);
        return false;
    }
    Walk w = {.fn = fn, .ctx = ctx}; /* what is held is no SVC's and no thread's */
    for (int i = 0; i < 2; i++) {
        const uint64_t size = __atomic_load_n(&g_hold[i].size, __ATOMIC_ACQUIRE);
        if (size) {
            walk_name(&w, O2N_GATE_NAMED_HOLD, get64(&g_hold[i].addr), size);
        }
    }
    bool all = true;
    for (const Flight *e = g_flight; e < g_flight + O2N_GATE_MAX_THREADS; e++) {
        w.owner = __atomic_load_n(&e->owner, __ATOMIC_ACQUIRE);
        /* One paused before it was whole has mapped nothing yet. */
        if (w.owner && __atomic_load_n(&e->whole, __ATOMIC_ACQUIRE)) {
            all &= walk_flight(&w, e);
        }
    }
    if (!all) {
        __atomic_store_n(&g_refused_why, O2N_GATE_REFUSED_IPC, __ATOMIC_RELEASE);
    }
    return all;
}

/* ---- One call ---- */

typedef struct {
    O2nGateFrame *f;
    uint64_t *r;        /* the registers it goes to the kernel with and answers in */
    const uint64_t *in; /* as the game gave them */
    uint64_t fp;        /* the game's x29 */
    const char *note;   /* for the trace */
    uint32_t n;
} Call;

static void pass_on(const Call *c)
{
    o2n_svc_invoke(c->r, c->n);
}

static bool succeeded(const Call *c)
{
    return (uint32_t)c->r[0] == 0;
}

static void answer(const Call *c, uint32_t rc, uint64_t value)
{
    c->r[0] = rc;
    c->r[1] = value;
}

/* The game's svc instruction. The call into the gate returns to the stub's
   `ldp x29, x30`, and the branch after it goes back behind that svc. */
static uint64_t site_of(const O2nGateFrame *f)
{
    const uint32_t branch = ((const uint32_t *)(uintptr_t)f->lr)[1];
    if (branch >> 26 != 0x05) {
        return 0;
    }
    return f->lr + (uint64_t)(int64_t)((int32_t)(branch << 6) >> 4);
}

/* The game's x30: the stub left it and x29 right above the frame. */
static uint64_t caller_of(const O2nGateFrame *f)
{
    const uint64_t *const saved = (const uint64_t *)(f + 1); /* x29, x30 */
    return saved[1];
}

static Place site_place(const Call *c)
{
    return place_of(site_of(c->f));
}

/* Text of the game, cut at the first byte that is not readable. */
static void copy_text(char *dst, size_t size, uint64_t src, size_t most)
{
    size_t n = 0;
    o2n_gate_commit(src, most);
    for (; n + 1 < size && n < most && o2n_gate_readable(src + n, 1); n++) {
        const char ch = *(const char *)(uintptr_t)(src + n);
        if (!ch) {
            break;
        }
        dst[n] = ch >= 0x20 && ch < 0x7F ? ch : '?';
    }
    dst[n] = 0;
}

static uint32_t g_traced[0x100];

static void trace(const Call *c)
{
    if (g_o2n_gate.trace.svc == O2N_TRACE_OFF ||
        (count_one(&g_traced[c->n & 0xFF]) >= 4 && g_o2n_gate.trace.svc == O2N_TRACE_FIRST)) {
        return;
    }
    o2n_log(O2N_LOG_INFO, "svc %02x %s @%s (%lx %lx %lx %lx) -> %x %lx%s%s", c->n,
            o2n_gate_svc_name(c->n), site_place(c).text, LU(c->in[0]), LU(c->in[1]), LU(c->in[2]), LU(c->in[3]),
            (uint32_t)c->r[0], LU(c->r[1]), c->note[0] ? " " : "", c->note);
}

/* ---- The heap and memory figures ---- */

/* The lazy heap takes memory as it is touched: only its size changes here. */
static void set_lazy_heap(Call *c, uint64_t want)
{
    c->note = "(lazy heap)";
    if (want & 0x1FFFFF) {
        answer(c, RC_INVALID_SIZE, 0);
        return;
    }
    if (want > g_o2n_gate.lazy_cap) {
        O2N_ERR("game SetHeapSize(0x%lx): the lazy heap has room for 0x%lx only; the game gets "
                "OutOfMemory",
                LU(want), LU(g_o2n_gate.lazy_cap));
        answer(c, RC_OUT_OF_MEMORY, 0);
        return;
    }
    const uint64_t old = __atomic_exchange_n(&g_o2n_commit.limit, want, __ATOMIC_ACQ_REL);
    O2N_INFO("game SetHeapSize(0x%lx): the lazy heap is at 0x%lx and had size 0x%lx, with %lu MiB "
             "in memory%s", LU(want),
             LU(g_o2n_gate.lazy_base), LU(old), LU(o2n_commit_bytes(&g_o2n_commit) >> 20),
             want < old ? "; what lies past the new end keeps its memory" : "");
    answer(c, 0, g_o2n_gate.lazy_base);
}

/* Plain heap memory in one piece. */
static bool heap_block_covers(uint64_t addr, uint64_t size)
{
    MemoryInfo block;
    const uint64_t end = block_at(addr, &block);
    return end && block.addr <= addr && end >= addr + size && block.type == MemType_Heap &&
           !(Perm_Rw & ~block.perm) && !block.attr;
}

/* Without lazy memory the game's heap is the kernel's behind the runtime's
   reserve: the kernel's must end at base + reserve + want. The kernel counts
   from its region's start, which can lie 2 MiB below the base the runtime was
   given, so the size is corrected until the end is right. */
static void set_kernel_heap(Call *c, uint64_t want)
{
    c->note = "(virtualized)";
    const uint64_t base = g_o2n_gate.heap_base, game = game_heap_start(), end = game + want;
    const uint64_t region = own_info(INFO_HEAP_ADDR);
    uint64_t size = end - base, start = 0;
    uint32_t rc = 0;
    int calls = 0;
    for (bool again = true; again;) {
        rc = ask_kernel(0x01, size, 0, &start);
        calls++;
        again = calls < 3 && !rc && start <= base && start + size != end;
        if (again) {
            size = end - start;
        }
    }
    O2N_INFO("game SetHeapSize(0x%lx): the kernel's heap begins at 0x%lx (its region at 0x%lx "
             "until now), the launcher at 0x%lx; size really set 0x%lx, by %d call(s) -> 0x%x",
             LU(want), LU(start), LU(region), LU(base), LU(size), calls, rc);
    if (rc) {
        answer(c, rc, 0);
    } else if (start + size != end || start > base || (want && !heap_block_covers(game, want))) {
        O2N_ERR("heap: the game should have [0x%lx, 0x%lx), but the kernel's heap is [0x%lx, "
                "0x%lx); it gets OutOfMemory",
                LU(game), LU(end), LU(start), LU(start + size));
        answer(c, RC_OUT_OF_MEMORY, 0);
    } else {
        answer(c, 0, game);
    }
}

static void svc_set_heap_size(Call *c)
{
    const uint64_t want = c->r[1];
    if (want > 1ull << 40) {
        answer(c, RC_INVALID_SIZE, 0);
    } else if (g_o2n_gate.lazy) {
        set_lazy_heap(c, want);
    } else {
        set_kernel_heap(c, want);
    }
}

/* With the lazy heap: the alias region ends where its range starts, the heap
   region is that range, and the totals leave room for a heap of the profile's
   size. The used memory counts the heap as the game sized it, not as mapped. */
static bool lazy_info(uint32_t id, uint64_t *value)
{
    const O2nGateConfig *const g = &g_o2n_gate;
    switch (id) {
    case INFO_ALIAS_SIZE:
        *value = (g->lazy_side ? g->lazy_side : g->lazy_b) - g->lazy_alias;
        return true;
    case INFO_HEAP_ADDR:
        *value = g->lazy_base;
        return true;
    case INFO_HEAP_SIZE:
        *value = g->lazy_cap;
        return true;
    case INFO_TOTAL:
        *value = g->lazy_used7 + g->lazy_heap;
        return true;
    case INFO_TOTAL_APP:
        *value = g->lazy_used22 + g->lazy_heap;
        return true;
    case INFO_USED:
    case INFO_USED_APP:
        *value = less(own_info(id), o2n_commit_bytes(&g_o2n_commit)) + HEAP_HEADROOM +
                 __atomic_load_n(&g_o2n_commit.limit, __ATOMIC_ACQUIRE);
        return true;
    default:
        return false;
    }
}

/* Start and length of a region at once; the first error if any. */
static uint32_t kernel_region(uint32_t id, uint64_t handle, uint64_t *start, uint64_t *size)
{
    const uint32_t a = kernel_info(id, handle, start), b = kernel_info(id + 1, handle, size);
    return a ? a : b;
}

static void get_info(Call *c)
{
    static const char unsure[] = "(gate answer, unverified)";
    uint64_t *r = c->r, value, start, size;
    const uint32_t id = (uint32_t)r[1];
    const uint64_t handle = r[2];
    const bool self = handle == CUR_PROCESS_HANDLE;
    if (g_o2n_gate.lazy && self && r[3] == 0 && lazy_info(id, &value)) {
        c->note = "(lazy heap)";
        answer(c, 0, value);
        return;
    }
    switch (id) {
    /* Ids only the game's own kernel has. 29 and 30 are a region's address and
       size: an empty one behind the alias region, as emulators answer. */
    case 29:
    case 30: {
        const uint32_t rc = kernel_region(INFO_ALIAS_ADDR, handle, &start, &size);
        c->note = unsure;
        answer(c, rc, id == 29 ? start + size : 0);
        return;
    }
    case 31:
    case 32:
    case 33:
        c->note = unsure;
        answer(c, 0, id == 33 ? 0x1000 : 0);
        return;
    case INFO_HEAP_ADDR:
    case INFO_HEAP_SIZE:
        if (self) {
            const uint32_t rc = kernel_region(INFO_HEAP_ADDR, handle, &start, &size);
            const uint64_t game = game_heap_start();
            c->note = "(virtualized)";
            answer(c, rc, id == INFO_HEAP_ADDR ? game : less(start + size, game));
            return;
        }
        break;
    default:
        break;
    }
    pass_on(c);
    if (!succeeded(c)) {
        return;
    }
    if (self && id == INFO_CORES) {
        r[1] &= APP_CORES; /* with fourth_core too: only threads it puts there go to 3 */
    } else if (self && id == INFO_USED) {
        r[1] = less(r[1], g_o2n_gate.own_bytes) + HEAP_HEADROOM;
        c->note = "(+8 MiB launcher headroom)";
    } else if (self && id == INFO_USED_APP) {
        r[1] = less(r[1], g_o2n_gate.own_bytes);
    } else if (g_o2n_gate.scale_ticks && (id == INFO_IDLE_TICKS || id == INFO_THREAD_TICKS)) {
        r[1] = scale_tick(r[1]);
        c->note = "(ticks scaled)";
    }
}

/* The game sizes its heap from some of these: the first use of each is told. */
static void svc_get_info(Call *c)
{
    static const uint8_t ids[] = {INFO_TOTAL, INFO_USED, INFO_TOTAL_APP, INFO_USED_APP};
    static uint32_t told[O2N_ARRAY_SIZE(ids)];
    get_info(c);
    for (size_t i = 0; i < O2N_ARRAY_SIZE(ids); i++) {
        if ((uint32_t)c->in[1] == ids[i] && !count_one(&told[i])) {
            O2N_INFO("game GetInfo %u (handle 0x%lx, sub %lu) -> 0x%x, 0x%lx (%lu MiB) %s; not "
                     "asked for before",
                     ids[i], LU(c->in[2]), LU(c->in[3]), (uint32_t)c->r[0], LU(c->r[1]),
                     LU(c->r[1] >> 20), c->note);
        }
    }
}

static void svc_query_memory(Call *c)
{
    pass_on(c);
    if (succeeded(c)) {
        tell_memory((MemoryInfo *)(uintptr_t)c->in[0], c->in[2]);
    }
}

/* The SDK maps these at random addresses among the ranges it takes for free
   and picks again only on InvalidCurrentMemory; anything else aborts the game.
   The kernel refuses its heap and alias regions with InvalidMemoryRegion, so
   where the game is not told of them that answer is changed. (Stacks are
   mapped at random too, but there it picks again on any error.) */
static void svc_map_shared(Call *c)
{
    static uint32_t told;
    pass_on(c);
    if (c->n == 0x13 && succeeded(c) && c->in[2] == O2N_HID_SHMEM_SIZE) {
        uint64_t none = 0;
        __atomic_compare_exchange_n(&g_o2n_hid_shmem, &none, c->in[1], false, __ATOMIC_RELEASE,
                                    __ATOMIC_RELAXED);
    }
    if ((uint32_t)c->r[0] != RC_MEMORY_REGION || !in_untold_region(c->in[1], c->in[2])) {
        return;
    }
    c->r[0] = RC_CURRENT_MEMORY;
    c->note = "(part of a region hidden from the game, so it is told the place is taken)";
    if (count_one(&told) < 4) {
        O2N_INFO("svc 0x%x at 0x%lx+0x%lx lies in a heap or alias region of the kernel that is "
                 "hidden from the game; InvalidCurrentMemory makes it try elsewhere",
                 c->n, LU(c->in[1]), LU(c->in[2]));
    }
}

static void svc_unmap_shared(Call *c)
{
    if (c->in[1] && get64(&g_o2n_hid_shmem) == c->in[1]) {
        __atomic_store_n(&g_o2n_hid_shmem, 0, __ATOMIC_RELEASE); /* before it is gone */
    }
    pass_on(c);
}

/* ---- Memory the game maps itself ---- */

#define PHYS_BIG (32ull << 20)
#define PHYS_BIG_LINES 24u
#define PHYS_FAIL_LINES 8u /* then every 64th failure */
#define PHYS_UNKNOWN UINT64_MAX

static uint32_t g_phys_big_told;

/* Bytes of the range that are mapped; PHYS_UNKNOWN if the kernel does not say
   or it has too many blocks. */
static uint64_t mapped_bytes(uint64_t addr, uint64_t size)
{
    const uint64_t end = addr + size;
    uint64_t sum = 0;
    for (int blocks = 0; addr < end; blocks++) {
        MemoryInfo block;
        const uint64_t next = blocks < 256 ? block_at(addr, &block) : 0;
        if (!next) {
            return PHYS_UNKNOWN;
        }
        if ((block.type & 0xFF) != MemType_Unmapped) {
            sum += (next < end ? next : end) - addr;
        }
        addr = next;
    }
    return sum;
}

static uint64_t given_back_mib(void)
{
    return get64(&g_o2n_gb.out) >> 20;
}

/* Makes a map that failed for want of memory again after each wait for a
   reclaim pass: the game's console has far more memory, and its heap holds
   pages it never wrote. When two passes found nothing the game gets the
   failure (an SDK may map until one fails and then trim its caches). Returns
   how often the map was made again. */
static uint32_t phys_again(Call *c)
{
    const uint32_t *const empty = &g_o2n_commit.oom_empty;
    const uint32_t empty_before = __atomic_load_n(empty, __ATOMIC_ACQUIRE);
    O2nOomPatience patience = {0};
    uint32_t again = 0;
    while (o2n_commit_rc_waits((uint32_t)c->r[0]) &&
           __atomic_load_n(empty, __ATOMIC_ACQUIRE) - empty_before < 2 &&
           o2n_commit_oom_again(&patience)) {
        o2n_memcpy(c->r, c->in, 8 * sizeof(uint64_t));
        pass_on(c);
        again++;
    }
    return again;
}

static void phys_wait(Call *c)
{
    const uint32_t tries = phys_again(c);
    if (!tries) {
        return;
    }
    static uint32_t told;
    const bool ok = succeeded(c);
    add64(ok ? &g_o2n_gate_phys.oom_waited : &g_o2n_gate_phys.oom_failed, 1);
    if (count_one(&told) >= PHYS_FAIL_LINES) {
        return;
    }
    O2N_INFO("game memory: a MapPhysicalMemory(0x%lx, %lu KiB) that was short of memory, "
             "called at %s, %s after %u waits for a reclaim pass, each up to %u ms",
             LU(c->in[0]), LU(c->in[1] >> 10), site_place(c).text, ok ? "succeeded" : "still failed", tries,
             (unsigned)(O2N_COMMIT_OOM_WAIT_NS / 1000000));
}

static void phys_failed(const Call *c)
{
    static uint32_t told;
    O2nGatePhys *const p = &g_o2n_gate_phys;
    const uint32_t rc = (uint32_t)c->r[0];
    const uint64_t count = __atomic_add_fetch(&p->failed, 1, __ATOMIC_RELAXED);
    uint32_t none = 0;
    __atomic_compare_exchange_n(&p->first_rc, &none, rc, false, __ATOMIC_RELAXED,
                                __ATOMIC_RELAXED);
    const bool again = __atomic_exchange_n(&p->pending, 1, __ATOMIC_RELAXED) != 0;
    if (count_one(&told) >= PHYS_FAIL_LINES && count % 64) {
        return;
    }
    const Place at = site_place(c);
    O2N_ERR("game memory: MapPhysicalMemory(0x%lx, %lu KiB) at %s failed with 0x%x (failure "
            "%lu%s). Mapped by the game itself: %lu MiB, of which the runtime has given back "
            "%lu MiB; lazy memory: %lu MiB; free in the process: %lu MiB",
            LU(c->in[0]), LU(c->in[1] >> 10), at.text, rc, LU(count),
            again ? ", the map before failed too" : "", LU(get64(&p->mapped) >> 20),
            LU(given_back_mib()), LU(o2n_commit_bytes(&g_o2n_commit) >> 20), LU(free_mib()));
}

static void phys_mapped(const Call *c, uint64_t bytes)
{
    O2nGatePhys *const p = &g_o2n_gate_phys;
    const uint64_t now = __atomic_add_fetch(&p->mapped, bytes, __ATOMIC_RELAXED);
    add64(&p->maps, 1);
    raise64(&p->peak, now);
    const bool recovered = __atomic_exchange_n(&p->pending, 0, __ATOMIC_RELAXED) != 0;
    if (!recovered && (bytes < PHYS_BIG || count_one(&g_phys_big_told) >= PHYS_BIG_LINES)) {
        return;
    }
    O2N_INFO("game memory: %sanother %lu MiB at 0x%lx, mapped by %s; that makes %lu MiB mapped by "
             "the game itself (the runtime has given back %lu MiB of it)",
             recovered ? "after the failed map(s), " : "", LU(bytes >> 20), LU(c->in[0]),
             site_place(c).text, LU(now >> 20), LU(given_back_mib()));
}

static void phys_unmapped(const Call *c, uint64_t bytes)
{
    O2nGatePhys *const p = &g_o2n_gate_phys;
    lower64(&p->mapped, bytes);
    add64(&p->unmaps, 1);
    if (bytes >= PHYS_BIG && count_one(&g_phys_big_told) < PHYS_BIG_LINES) {
        O2N_INFO("game memory: %lu MiB unmapped at 0x%lx by %s", LU(bytes >> 20), LU(c->in[0]),
                 site_place(c).text);
    }
}

/* MapPhysicalMemory and UnmapPhysicalMemory (addr, size). Parts of the range
   may be in the asked state already, so the change is measured. */
static void svc_physical_memory(Call *c)
{
    const bool map = c->n == 0x2C;
    const uint64_t addr = c->in[0], size = c->in[1], before = mapped_bytes(addr, size);
    pass_on(c);
    if (map) {
        phys_wait(c);
    }
    if (!succeeded(c)) {
        if (map) {
            phys_failed(c);
        }
        return;
    }
    const uint64_t after = mapped_bytes(addr, size);
    const uint64_t less_mapped = map ? before : after, more_mapped = map ? after : before;
    const bool known = before != PHYS_UNKNOWN && after != PHYS_UNKNOWN &&
                       more_mapped >= less_mapped;
    const uint64_t changed = known ? more_mapped - less_mapped : size;
    o2n_nvn_gb_forget(addr, size); /* what the runtime gave back there is the game's again */
    if (map) {
        phys_mapped(c, changed);
    } else {
        phys_unmapped(c, changed);
    }
}

void o2n_gate_phys_status(bool final)
{
    static uint64_t told; /* supervisor only */
    const O2nGatePhys *const p = &g_o2n_gate_phys;
    const uint64_t maps = get64(&p->maps), unmaps = get64(&p->unmaps), failed = get64(&p->failed);
    const uint64_t calls = maps + unmaps + failed;
    if (!calls || (calls == told && !final)) {
        return;
    }
    told = calls;
    O2N_INFO("game memory: the game itself has %lu MiB mapped (MapPhysicalMemory; at most %lu "
             "MiB so far), with %lu maps, %lu unmaps and %lu failed maps%s; %lu maps worked "
             "after a wait for a reclaim pass; %lu MiB free in the process",
             LU(get64(&p->mapped) >> 20), LU(get64(&p->peak) >> 20), LU(maps), LU(unmaps),
             LU(failed), failed ? ", see the first ones above" : "", LU(get64(&p->oom_waited)),
             LU(free_mib()));
}

/* ---- Threads ---- */

/* -2 stands for the default core of the process, which is where the main thread
   stays. Threads of equal priority do not take turns on a core, so one worker with
   a lot to do could keep the main thread waiting for seconds. If it may use all
   cores, it goes to a free one. */
static const char *free_of_default_core(uint32_t thread)
{
    const bool done = R_SUCCEEDED(svcSetThreadCoreMask(thread, -3, APP_CORES));
    return done ? " (any core)" : " (any core refused)";
}

static void svc_create_thread(Call *c)
{
    const uint64_t entry = c->in[1];
    const int32_t core = (int32_t)c->in[5], prio = (int32_t)c->in[4], sent = fold_core(core, prio);
    const char *note = sent == core ? "" : " (folded)";
    c->r[5] = (uint32_t)sent;
    pass_on(c);
    const uint32_t rc = (uint32_t)c->r[0], thread = (uint32_t)c->r[1];
    u64 id = 0;
    add64(&g_o2n_gate_stats.threads_created, 1);
    if (!c->r[0]) {
        svcGetThreadId(&id, thread);
        o2n_gate_note_thread(thread);
        if (core >= 3) {
            pinned_note(thread, bit((uint32_t)core));
        } else if (core == -2) {
            note = free_of_default_core(thread);
        }
    }
    O2N_INFO("game thread: entry %s prio %d core %d%s -> 0x%x handle 0x%x id %lu",
             place_of(entry).text, prio, core, note, rc, thread, LU(id));
}

static void svc_exit_thread(Call *c)
{
    tid_drop(tls_base() >> 9);
    pinned_leave();
    pass_on(c);
}

O2nGateSleeps o2n_gate_sleeps(void)
{
    return (O2nGateSleeps){.yields = get64(&g_sleeps.yields),
                           .sleeps = get64(&g_sleeps.sleeps),
                           .sleep_ns = get64(&g_sleeps.sleep_ns)};
}

/* The values 0, -1 and -2 are yields, which let in threads of equal priority
   only. The game's locks spin with them, which works with as many cores as a
   Switch 2 has; with fewer, the owner of the lock may need the very core that
   the spinning thread never leaves. A short sleep frees the core for
   anybody. */
static void svc_sleep_thread(Call *c)
{
    static bool told;
    const int64_t ns = (int64_t)c->r[0];
    if (ns > 0) {
        add64(&g_sleeps.sleeps, 1);
        add64(&g_sleeps.sleep_ns, (uint64_t)ns);
    } else {
        add64(&g_sleeps.yields, 1);
        if (!__atomic_load_n(&told, __ATOMIC_RELAXED) &&
            !__atomic_exchange_n(&told, true, __ATOMIC_RELAXED)) {
            O2N_INFO("game yields (svcSleepThread %ld) are made sleeps of %u us: otherwise a "
                     "thread that spins keeps those of lower priority off its core",
                     (long)ns, (unsigned)(O2N_GATE_YIELD_SLEEP_NS / 1000));
        }
        c->r[0] = O2N_GATE_YIELD_SLEEP_NS;
        c->note = "(yield made a short sleep)";
    }
    pass_on(c);
}

/* The list gets the new priority first: prio_lower (caller_prio.h) may be
   writing the old one at this moment, and looks at the list again after. */
static void svc_set_priority(Call *c)
{
    u64 id;
    GivenChange change = {0};
    if (R_SUCCEEDED(svcGetThreadId(&id, (Handle)c->in[0]))) {
        change = threads_give(id, (uint32_t)c->in[1]);
    }
    pass_on(c);
    if (!succeeded(c)) {
        threads_undo(&change);
    } else if (share3_used()) {
        /* Made more urgent than the main thread it has to leave core 3, and may come back. */
        const uint32_t i = share3_slot(id);
        if (share3_worker(i)) {
            share3_apply(i, (uint32_t)c->in[0]);
        }
    }
}

static void svc_set_core_mask(Call *c)
{
    const Handle handle = (Handle)c->in[0];
    const int32_t core = (int32_t)c->in[1];
    const uint64_t mask = c->in[2];
    int32_t sent_core = core;
    uint64_t sent = mask;
    if (core >= 3 || mask > APP_CORES) {
        s32 prio = -1;
        svcGetThreadPriority(&prio, handle);
        sent_core = fold_core(core, prio);
        sent = fold_mask(mask, prio) | (sent_core >= 0 ? bit((uint32_t)sent_core) : 0);
        if (sent != mask || sent_core != core) {
            c->note = "(cores folded)";
        }
        c->r[1] = (uint32_t)sent_core;
        c->r[2] = sent;
    }
    u64 tid = 0;
    svcGetThreadId(&tid, handle);
    if (share3_used()) {
        sent = share3_mask(share3_slot(tid), mask, sent);
        c->r[2] = sent;
    }
    pass_on(c);
    if (succeeded(c)) {
        pinned_note(handle, mask);
    }
    O2N_INFO("game thread %lu: core mask 0x%lx, ideal core %d -> mask 0x%lx, ideal %d: 0x%x",
             LU(tid), LU(mask), core, LU(sent), sent_core, (uint32_t)c->r[0]);
}

/* A worker that shares core 3 has the mask the game gave it. */
static void svc_get_core_mask(Call *c)
{
    pass_on(c);
    u64 tid = 0;
    if (share3_used() && succeeded(c) && R_SUCCEEDED(svcGetThreadId(&tid, (Handle)c->in[2])) &&
        share3_worker(share3_slot(tid))) {
        c->r[2] &= APP_CORES;
    }
}

static void svc_get_core(Call *c)
{
    pass_on(c);
    const int32_t core = vcore_here();
    if (core >= 0) {
        c->r[0] = (uint32_t)core;
    } else if (share3_used() && c->r[0] > 2) {
        /* A worker on the core the game does not know. The number has to stay below 3, the size
           of the game's tables. Two threads that run at once can then both have number 2: right
           only for a game that never uses it in place of a lock. */
        c->r[0] = 2;
    }
}

static uint64_t ticks_now(void)
{
    return armGetSystemTick();
}

/* lock_spin (o2n/lockspin.h), for ArbitrateLock(owner, addr, tag): the lock
   word is watched for a moment first. When it changes, the call is answered as
   the kernel answers a word that is not as given, and the SDK's lock loop tries
   again. The SDK has just written the word, so it can be read. */
static void svc_arbitrate_lock(Call *c)
{
    static uint64_t limit;
    const uint64_t addr = c->r[1];
    if (!__atomic_load_n(&g_o2n_lock_spin.on, __ATOMIC_RELAXED) || (addr & 3)) {
        pass_on(c);
        return;
    }
    if (!limit) {
        limit = armNsToTicks(O2N_LOCK_SPIN_NS);
    }
    O2nGateStats *s = &g_o2n_gate_stats;
    const O2nLockLook look = o2n_lock_spin((const volatile uint32_t *)(uintptr_t)addr,
                                           (uint32_t)c->r[0] | O2N_LOCK_WAIT_BIT, limit, ticks_now);
    add64(&s->lock_spins, 1);
    add64(&s->lock_spin_ticks, look.spent);
    if (!look.changed) {
        pass_on(c);
        return;
    }
    add64(look.word ? &s->lock_spin_moved : &s->lock_spin_freed, 1); /* moved: it has a new owner */
    c->r[0] = 0;
    c->note = "(unlocked while the gate was looking at it)";
}

static void svc_get_tick(Call *c)
{
    pass_on(c);
    const uint64_t t = c->r[0];
    c->r[0] = g_o2n_gate.scale_ticks ? scale_tick(t) : t;
}

/* ---- Sessions ---- */

static void svc_close_handle(Call *c)
{
    const uint32_t handle = (uint32_t)c->r[0];
    if (!o2n_ipc_closing(handle)) {
        c->r[0] = 0;
        return;
    }
    threads_forget(handle);
    pass_on(c);
}

/* The runtime closed its own sm: session just before the game started, and the
   slot is free only once sm has closed its end too (loader.c o2n_sm_reopen).
   The game's connect waits up to a second for that. */
static void svc_connect_port(Call *c)
{
    enum { WAIT_MS = 5, TRIES = 200, KERNEL_READS = 12 };
    char port[KERNEL_READS + 4];
    copy_text(port, sizeof(port), c->in[1], KERNEL_READS);
    const bool sm = !o2n_strcmp(port, "sm:");
    int waits = 0;
    pass_on(c);
    while (sm && (uint32_t)c->r[0] == RC_OUT_OF_SESSIONS && ++waits < TRIES) {
        svcSleepThread(WAIT_MS * 1000000ll);
        o2n_memcpy(c->r, c->in, 8 * sizeof(uint64_t));
        pass_on(c);
    }
    if (waits) {
        O2N_INFO("game ConnectToNamedPort(\"%s\"): got a session after %d ms, as none was free",
                 port, waits * WAIT_MS);
    }
    if (succeeded(c)) {
        o2n_ipc_opened((uint32_t)c->r[1], port);
    }
    O2N_INFO("game ConnectToNamedPort(\"%s\") -> 0x%x", port, (uint32_t)c->r[0]);
}

/* The longest request since o2n_gate_take_longest was last asked. Its parts
   are stored one by one, so two that end together may mix. */
static struct {
    uint64_t ticks;
    uint32_t session, cmd;
} g_longest;

O2nGateLongest o2n_gate_take_longest(void)
{
    const uint32_t session = __atomic_load_n(&g_longest.session, __ATOMIC_RELAXED);
    const uint32_t cmd = __atomic_load_n(&g_longest.cmd, __ATOMIC_RELAXED);
    return (O2nGateLongest){__atomic_exchange_n(&g_longest.ticks, 0, __ATOMIC_ACQ_REL), session, cmd};
}

static void note_longest(uint64_t ticks, uint32_t session, uint32_t cmd)
{
    uint64_t most = get64(&g_longest.ticks);
    while (ticks > most) {
        if (__atomic_compare_exchange_n(&g_longest.ticks, &most, ticks, false, __ATOMIC_ACQ_REL,
                                        __ATOMIC_RELAXED)) {
            __atomic_store_n(&g_longest.session, session, __ATOMIC_RELAXED);
            __atomic_store_n(&g_longest.cmd, cmd, __ATOMIC_RELAXED);
            return;
        }
    }
}

/* Requests the runtime itself makes while it answers one of the game's: with
   the same SVC and message buffer. */
static uint32_t send_own(void *svc, uint32_t session, void *msg, size_t cap)
{
    return *(const uint32_t *)svc == 0x22 ? svcSendSyncRequestWithUserBuffer(msg, cap, session)
                                          : svcSendSyncRequest(session);
}

static void send_to_service(const Call *c, O2nIpcCall *ipc, uint32_t session)
{
    const uint64_t t0 = armGetSystemTick();
    pass_on(c);
    const uint64_t ticks = armGetSystemTick() - t0;
    if (ipc->queued) {
        ipc->queued_us = (uint32_t)(armTicksToNs(ticks) / 1000);
    }
    note_longest(ticks, session, ipc->req.cmd);
}

/* A game that keeps sending what a service refuses is stopped, with the place
   it does it from in the log. */
static void check_retries(const Call *c, const O2nIpcCall *ipc)
{
    const uint32_t most = g_o2n_gate.retry_stop; /* 0: never */
    if (most == 0 || ipc->streak < most) {
        return;
    }
    const uint64_t site = site_of(c->f);
    char object[16];
    object[0] = 0;
    if (ipc->req.domain) {
        o2n_snprintf(object, sizeof(object), ".%u", ipc->req.object_id);
    }
    O2N_ERR("game stopped: ipc %s%s cmd %u was tried %u times and never worked (last 0x%x), at %s",
            ipc->name, object, ipc->req.cmd, ipc->streak, ipc->result, place_of(site).text);
    o2n_gate_log_backtrace(O2N_LOG_ERROR, c->fp);
    stop_and_park(O2N_STOP_RETRY, ipc->result, ipc->req.cmd, ipc->handle, site);
}

/* A request, traced; changed if this console numbers the command otherwise,
   and answered here if the service must not see it (ipc.c). */
static void send_request(Call *c, uint32_t session, void *msg, size_t cap)
{
    uint32_t svc = c->n;
    map_for_ipc(svc, session, msg, cap);
    O2nIpcCall ipc;
    const O2nIpcSender by = {send_own, &svc, g_o2n_gate.trace.ipc};
    if (o2n_ipc_request(&ipc, &by, session, msg, cap)) {
        c->r[0] = ipc.local_kernel_rc;
    } else {
        send_to_service(c, &ipc, session);
    }
    o2n_ipc_end(&ipc, (uint32_t)c->r[0], msg, cap);
    check_retries(c, &ipc);
}

static void svc_send_request(Call *c)
{
    send_request(c, (uint32_t)c->r[0], armGetTls(), 0x100);
}

static void svc_send_request_buffer(Call *c)
{
    send_request(c, (uint32_t)c->r[2], (void *)(uintptr_t)c->r[0], (size_t)c->r[1]);
}

/* The answer arrives later, so it is not traced. */
static void svc_send_request_async(Call *c)
{
    const O2nIpcName session = o2n_ipc_name_of((uint32_t)c->in[3]);
    map_for_ipc(c->n, 0, (void *)(uintptr_t)c->in[1], (size_t)c->in[2]);
    pass_on(c);
    O2N_INFO("ipc %s: async request -> 0x%x (what comes back is not logged)", session.text,
             (uint32_t)c->r[0]);
}

/* ---- What the game says ---- */

static void svc_exit_process(Call *c)
{
    O2N_INFO("game called svcExitProcess (caller %s); backtrace:", place_of(caller_of(c->f)).text);
    o2n_gate_log_backtrace(O2N_LOG_INFO, c->fp);
    stop_and_park(O2N_STOP_EXIT, 0, 0, 0, site_of(c->f));
}

/* Most often a result: the first word of what the game points at. */
static uint64_t break_word(uint64_t addr, uint64_t size)
{
    const void *at = (const void *)(uintptr_t)addr;
    if (!addr || size < 4 || size > 0x1000 || !o2n_gate_readable(addr, size)) {
        return 0;
    }
    return size < 8 ? o2n_rd32(at) : o2n_rd64(at);
}

static void svc_break(Call *c)
{
    enum { DRIVER_REPORT_MS = 5000 };
    const uint32_t reason = (uint32_t)c->in[0];
    const uint64_t addr = c->in[1], size = c->in[2], site = site_of(c->f);
    if (reason >> 31) { /* it only tells, and wants to go on */
        O2N_INFO("game svcBreak notification 0x%x (buf 0x%lx size 0x%lx) at %s", reason, LU(addr),
                 LU(size), place_of(site).text);
        c->r[0] = 0;
        return;
    }
    const uint64_t word = break_word(addr, size);
    O2N_ERR("game called svcBreak(reason 0x%x, buf 0x%lx, size 0x%lx, first word 0x%lx) at %s, "
            "caller %s",
            reason, LU(addr), LU(size), LU(word), place_of(site).text,
            place_of(caller_of(c->f)).text);
    /* The wrapper around the svc keeps no frame, so x29 is its caller's and
       the chain starts at that one's caller. */
    o2n_gate_log_backtrace(O2N_LOG_ERROR, c->fp);
    /* Often the cause is a GPU fault, which the graphics service's thread reports. */
    o2n_nvn_fault_report_wait(DRIVER_REPORT_MS);
    stop_and_park(O2N_STOP_BREAK, reason, word, size, site);
}

static void svc_debug_string(Call *c)
{
    const char *text = (const char *)(uintptr_t)c->r[0];
    uint64_t len = c->r[1] < 200 ? c->r[1] : 200;
    if (len && o2n_gate_readable(c->r[0], len)) {
        while (len && (text[len - 1] == '\n' || text[len - 1] == '\r')) {
            len--;
        }
        O2N_INFO("game: %.*s", (int)len, text);
    }
    c->r[0] = 0;
}

/* ---- Dispatch ---- */

typedef void (*Handler)(Call *c);

/* The calls that do not just go to the kernel. */
static const Handler k_handlers[TRACKED_SVCS] = {
    [0x01] = svc_set_heap_size,
    [0x06] = svc_query_memory,
    [0x07] = svc_exit_process,
    [0x08] = svc_create_thread,
    [0x0A] = svc_exit_thread,
    [0x0B] = svc_sleep_thread,
    [0x0D] = svc_set_priority,
    [0x0E] = svc_get_core_mask,
    [0x0F] = svc_set_core_mask,
    [0x10] = svc_get_core,
    [0x13] = svc_map_shared,
    [0x14] = svc_unmap_shared,
    [0x16] = svc_close_handle,
    [0x1A] = svc_arbitrate_lock,
    [0x1E] = svc_get_tick,
    [0x1F] = svc_connect_port,
    [0x21] = svc_send_request,
    [0x22] = svc_send_request_buffer,
    [0x23] = svc_send_request_async,
    [0x26] = svc_break,
    [0x27] = svc_debug_string,
    [0x29] = svc_get_info,
    [0x2C] = svc_physical_memory,
    [0x2D] = svc_physical_memory,
    [0x51] = svc_map_shared, /* MapTransferMemory(handle, addr, size, perm) */
};

static uint32_t g_unknown_told[0x80];

/* An SVC only the game's own kernel has. */
static void not_implemented(Call *c)
{
    if (!count_one(&g_unknown_told[c->n - TRACKED_SVCS])) {
        O2N_ERR("svc 0x%x at %s does not exist on a Switch 1; the game gets 0x%x (NotImplemented)",
                c->n, site_place(c).text, RC_NOT_IMPLEMENTED);
    }
    c->r[0] = RC_NOT_IMPLEMENTED;
    c->note = "(not implemented)";
}

static bool permitted(uint32_t n)
{
    return n < 0x100 && (g_o2n_gate.svc_allowed[n / 8] >> (n % 8) & 1);
}

static void refuse(const Call *c)
{
    const uint64_t site = site_of(c->f);
    O2N_ERR("svc 0x%x at %s: the game's NPDM does not allow it, and on a console the kernel would "
            "stop the game for it",
            c->n, place_of(site).text);
    stop_and_park(O2N_STOP_BAD_SVC, c->n, 0, 0, site);
}

static void dispatch(Call *c)
{
    const uint32_t n = c->n;
    add64(&g_o2n_gate_stats.svc_calls, 1);
    if (n < 0x100) {
        add64(&g_o2n_gate_stats.svc_by_num[n], 1);
    }
    if (__atomic_load_n(&g_o2n_stop.reason, __ATOMIC_ACQUIRE) != O2N_STOP_NONE) {
        /* The runtime closes the game's sessions now and opens its own, which
           may get the same handles: no call of the game may run any more. */
        o2n_gate_park();
    }
    if (!permitted(n)) {
        refuse(c);
    }
    const bool lazy = g_o2n_gate.lazy;
    if (n >= TRACKED_SVCS) {
        not_implemented(c);
    } else {
        for (const MemArg *a = k_mem_args[n]; lazy && a < k_mem_args[n] + 2 && a->unit; a++) {
            map_for_svc(c->r[a->addr], arg_size(a, c->r), n);
        }
        if (k_handlers[n]) {
            k_handlers[n](c);
        } else {
            pass_on(c);
        }
    }
    if (lazy && !succeeded(c)) {
        check_unmapped(n, c->in, (uint32_t)c->r[0]);
    }
    trace(c);
}

/* Where a call came from: the wrapper's caller, then its frame chain. */
static void call_chain(const Call *c, uint64_t at[O2N_FW_DEPTH])
{
    uint64_t fp = c->fp;
    at[0] = caller_of(c->f);
    for (int i = 1; i < O2N_FW_DEPTH; i++) {
        at[i] = 0;
        (void)frame_step(&fp, &at[i]);
    }
}

/* The chain is walked only for a new longest. */
static void keep_longest(O2nLongCall *longest, const Call *c, uint64_t what, uint64_t ticks)
{
    if (ticks > __atomic_load_n(&longest->ticks, __ATOMIC_ACQUIRE)) {
        call_chain(c, longest->from);
        longest->what = what;
        __atomic_store_n(&longest->ticks, ticks, __ATOMIC_RELEASE);
    }
}

/* A call of a watched thread: its time by kind, and where the longest since the
   last report came from. */
static void note_time(O2nFrameWaits *w, const Call *c, uint64_t ticks)
{
    const uint32_t kind = o2n_fw_kind(c->n);
    add64(&w->ticks[kind], ticks);
    add64(&w->calls[kind], 1);
    if (kind == O2N_FW_SLEEP) {
        keep_longest(&w->sleep, c, c->in[0], ticks);
    }
    keep_longest(&w->any, c, c->n, ticks);
}

void o2n_gate_dispatch(O2nGateFrame *f, uint64_t game_fp)
{
    uint64_t in[8];
    o2n_memcpy(in, f->x, sizeof(in));
    Call c = {.f = f, .r = f->x, .in = in, .fp = game_fp, .note = "", .n = f->num & 0xFFFF};
    /* ExitThread and ReturnFromException do not come back to free a slot, and
       name no memory. */
    const bool track = g_o2n_gate.lazy && c.n != 0x0A && c.n != 0x28;
    Flight *flight = track ? flight_begin(c.n, in) : NULL;
    const uint64_t tls = tls_base();
    O2nFrameWaits *watch = tls == get64(&g_o2n_frame.tls)  ? &g_o2n_frame.waits
                           : tls == get64(&g_o2n_feed.tls) ? &g_o2n_feed.waits
                                                           : NULL;
    if (watch) {
        const uint64_t t0 = armGetSystemTick();
        dispatch(&c);
        note_time(watch, &c, armGetSystemTick() - t0);
    } else {
        dispatch(&c);
    }
    if (track) {
        flight_end(flight);
    }
}

/* Between two runs: settings, reason to stop, counts and what was told. The
   claim on the reason goes last, as whoever takes it writes the reason. */
void o2n_gate_reset(void)
{
    static const struct {
        void *at;
        size_t size;
    } parts[] = {
        {&g_o2n_gate, sizeof(g_o2n_gate)}, {&g_o2n_stop, sizeof(g_o2n_stop)},
        {&g_o2n_gate_stats, sizeof(g_o2n_gate_stats)}, {g_traced, sizeof(g_traced)},
        {g_unknown_told, sizeof(g_unknown_told)}, {g_thread, sizeof(g_thread)},
    };
    for (size_t i = 0; i < O2N_ARRAY_SIZE(parts); i++) {
        o2n_memset(parts[i].at, 0, parts[i].size);
    }
    __atomic_store_n(&g_stop_claimed, 0, __ATOMIC_RELEASE);
}
