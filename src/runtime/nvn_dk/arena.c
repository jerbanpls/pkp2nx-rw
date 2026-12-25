/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- the GPU arena ---------------------------------------------------------------
 *
 * Large allocations of deko3d, the movie decoder and the command recorder:
 * pages of their own behind the runtime's heap, which grow and shrink with
 * SetHeapSize. Only with lazy memory, as the game has that end of the heap
 * otherwise. Any thread allocates and frees; the lock is for the size. */
static O2nSlab g_arena;
static bool g_arena_up; /* g_arena can be used: set once, for good */
static uint64_t g_arena_size;
static O2nSpin g_arena_lock = O2N_SPIN_INIT;

static bool arena_up(void)
{
    return __atomic_load_n(&g_arena_up, __ATOMIC_ACQUIRE);
}

/* Sets the process heap to the runtime's own part and `size` for the arena,
   which starts at *start then. */
static Result arena_heap(uint64_t size, uint8_t **start)
{
    void *heap = NULL;
    const Result rc = svcSetHeapSize(&heap, g_o2n_gate.heap_reserve + size);
    *start = (uint8_t *)heap + g_o2n_gate.heap_reserve;
    return rc;
}

/* Under the lock: grows the arena for an allocation of `need` bytes. */
static bool arena_grow(size_t need)
{
    if (!__atomic_load_n(&g_o2n_gate.lazy, __ATOMIC_ACQUIRE)) {
        return false;
    }
    const uint64_t more = O2N_ALIGN_UP((uint64_t)(need ? need : 1), GPU_ARENA_STEP);
    const uint64_t size = g_arena_size + more;
    if (size > GPU_ARENA_MAX) {
        return false;
    }
    uint8_t *start;
    const Result rc = arena_heap(size, &start);
    if (R_FAILED(rc)) {
        O2N_ERR("NVN: GPU arena: the heap could not grow to 0x%lx bytes: SetHeapSize gave 0x%x",
                LU(g_o2n_gate.heap_reserve + size), rc);
        return false;
    }
    if (g_arena_up ? !o2n_slab_grow(&g_arena, size) : !o2n_slab_init(&g_arena, start, more)) {
        return false;
    }
    __atomic_store_n(&g_arena_up, true, __ATOMIC_RELEASE);
    g_arena_size = size;
    O2N_INFO("NVN: the GPU arena now ends at %lu MiB, base 0x%lx (until here %lu KiB in use, %lu "
             "KiB at the most; a request of 0x%lx bytes made it grow)",
             LU(size >> 20), LU((uintptr_t)start),
             LU(g_arena.in_use >> 10), LU(g_arena.peak >> 10),
             LU(need));
    return true;
}

static void *arena_alloc(size_t align, size_t size)
{
    void *p = NULL;
    if (align <= O2N_SLAB_PAGE) {
        if (arena_up()) {
            p = o2n_slab_alloc(&g_arena, align, size);
        }
        if (!p) {
            o2n_spin_lock(&g_arena_lock);
            /* Once more: another thread may just have made it larger. */
            if (g_arena_up) {
                p = o2n_slab_alloc(&g_arena, align, size);
            }
            if (!p) {
                p = arena_grow(size) ? o2n_slab_alloc(&g_arena, align, size) : NULL;
            }
            o2n_spin_unlock(&g_arena_lock);
        }
    }
    return p;
}

/* What is free at the arena's end goes back to the system, in whole
   GPU_ARENA_STEPs: for when a big-scratch queue has gone. */
void o2n_gpu_arena_trim(void)
{
    if (!arena_up()) {
        return;
    }
    o2n_spin_lock(&g_arena_lock);
    const uint64_t was = g_arena_size, now = o2n_slab_trim(&g_arena, GPU_ARENA_STEP);
    uint8_t *start;
    const Result rc = now < was ? arena_heap(now, &start) : 0;
    if (R_FAILED(rc)) {
        o2n_slab_grow(&g_arena, was); /* still there */
        O2N_ERR("NVN: GPU arena: its unused end stays: SetHeapSize(0x%lx) gave 0x%x",
                LU(g_o2n_gate.heap_reserve + now), rc);
    } else if (now < was) {
        g_arena_size = now;
        O2N_INFO("NVN: GPU arena %lu MiB, %lu MiB given back (%lu KiB in use)", LU(now >> 20),
                 LU((was - now) >> 20), LU(g_arena.in_use >> 10));
    }
    o2n_spin_unlock(&g_arena_lock);
}

/* 16 bytes of alignment for a caller that names none. */
void *o2n_gpu_arena_alloc(size_t align, size_t size)
{
    return size ? arena_alloc(align ? align : 16, size) : NULL;
}

/* Whether p is in the arena. */
bool o2n_gpu_arena_owns(const void *p)
{
    return arena_up() && o2n_slab_owns(&g_arena, p);
}

/* Frees p if it is the arena's. */
static bool arena_free(void *p)
{
    if (!p || !o2n_gpu_arena_owns(p)) {
        return false;
    }
    o2n_slab_free(&g_arena, p);
    return true;
}

void o2n_gpu_arena_free(void *p)
{
    (void)arena_free(p);
}

/* Where the command recorder writes on when the game's command memory is
   full (o2n/nvn_cmd.h, nvn_command_ask), SPILL_CAP blocks at a time at most.
   Game threads call these, so mostly just the arena's spin lock: a kernel
   call only where the arena has to grow. */
#define SPILL_CAP 32768u /* 32 MiB */
static uint32_t g_spill_live, g_spill_peak;

/* The most blocks out at a time so far, for the log. */
static void spill_peak_note(uint32_t live)
{
    uint32_t top = __atomic_load_n(&g_spill_peak, __ATOMIC_RELAXED);
    while (live > top) { /* a failed exchange reads top again */
        if (__atomic_compare_exchange_n(&g_spill_peak, &top, live, true, __ATOMIC_RELAXED,
                                        __ATOMIC_RELAXED)) {
            return;
        }
    }
}

/* A block is counted before it exists, so that no two threads take the last
   place under the cap. */
static void *spill_alloc(void)
{
    const uint32_t live = __atomic_add_fetch(&g_spill_live, 1, __ATOMIC_RELAXED);
    if (live <= SPILL_CAP) {
        void *const block = arena_alloc(16, O2N_NVN_SPILL_BLOCK);
        if (block) {
            spill_peak_note(live);
            return block;
        }
    }
    __atomic_sub_fetch(&g_spill_live, 1, __ATOMIC_RELAXED);
    return NULL;
}

static void spill_free(void *block)
{
    const bool ours = arena_free(block);
    if (ours) {
        __atomic_sub_fetch(&g_spill_live, 1, __ATOMIC_RELAXED);
    }
}

/* Gives the recorder the three above. */
void o2n_gpu_arena_spill_hooks(void)
{
    g_o2n_nvn_spill_free = spill_free;
    g_o2n_nvn_spill_owns = o2n_gpu_arena_owns;
    /* Last: with it the recorder uses the others. */
    __atomic_store_n(&g_o2n_nvn_spill_alloc, spill_alloc, __ATOMIC_RELEASE);
}

/* --- memory for deko3d ------------------------------------------------------------ */

/* The scratch of the two big-scratch queues, which deko3d allocates in
   dkQueueCreate, gets addresses of its own in the side range of lazy memory:
   its memory goes back when the queue does. In the arena, whatever was
   allocated behind it since would keep it. */
#define SIDE_SLOT0 (16u << 20) /* the first tier's part of the range; the other has the rest */
#define SIDE_MIN (2u << 20)    /* the queue's other allocations are smaller */
static struct {
    uint64_t addr, size; /* size 0: not in use */
} g_side[2];
static int32_t g_side_tier = -1; /* set while dkQueueCreate makes that tier's queue */

/* For an allocation in that call; NULL: not from here. */
static void *side_alloc(size_t need)
{
    const int32_t tier = g_side_tier;
    if (tier < 0 || tier > 1 || g_side[tier].size || !g_o2n_gate.lazy_side) {
        return NULL;
    }
    const uint64_t start = tier ? SIDE_SLOT0 : 0, end = tier ? O2N_SIDE_SIZE : SIDE_SLOT0;
    const uint64_t addr = g_o2n_gate.lazy_side + start;
    const uint64_t size = O2N_ALIGN_UP((uint64_t)need, 0x10000ull);
    if (size > end - start) {
        return NULL;
    }
    const uint32_t rc = o2n_commit_svc_map(addr, size);
    if (rc) {
        O2N_ERR("NVN: no memory for big-scratch work: %lu MiB from svcMapPhysicalMemory gave 0x%x",
                LU(size >> 20), rc);
        return NULL;
    }
    g_side[tier].addr = addr;
    g_side[tier].size = size;
    return (void *)(uintptr_t)addr;
}

/* True if p is one of the two: its memory is given back. */
static bool side_free(const void *p)
{
    uint32_t t = 0;
    while (t < 2 && !(g_side[t].size && g_side[t].addr == (uint64_t)(uintptr_t)p)) {
        t++;
    }
    if (t == 2) {
        return false;
    }
    const uint32_t rc = o2n_commit_svc_unmap(g_side[t].addr, g_side[t].size);
    if (!rc) {
        O2N_INFO("NVN: returned %lu MiB that shaders with big scratch had used",
                 LU(g_side[t].size >> 20));
        g_side[t].size = 0;
    } else {
        O2N_ERR("NVN: big-scratch memory: svcUnmapPhysicalMemory gave 0x%x; this slot is not "
                "used again",
                rc);
    }
    return true;
}

static uint64_t g_dk_allocs; /* for dk_clear_check */

/* deko3d's allocator: scratch in the side range, what is large in the arena,
   the rest and what fits in neither on the runtime's heap. */
static DkResult dk_alloc(void *user, size_t align, size_t size, void **out)
{
    (void)user;
    void *p = NULL;
    if (g_side_tier >= 0 && size >= SIDE_MIN && align <= 0x10000) {
        p = side_alloc(size);
    }
    if (!p && size >= BIG_ALLOC) {
        p = arena_alloc(align, size);
    }
    if (!p) {
        p = memalign(align > 16 ? align : 16, size);
    }
    if (!p) {
        O2N_ERR("NVN: could not get 0x%lx bytes for deko3d", LU(size));
        return DkResult_OutOfMemory;
    }
    *out = p;
    __atomic_add_fetch(&g_dk_allocs, 1, __ATOMIC_RELAXED);
    return DkResult_Success;
}

static void dk_free(void *user, void *mem)
{
    (void)user;
    if (!side_free(mem) && !arena_free(mem)) {
        free(mem);
    }
}

/* --- deko3d's errors ---------------------------------------------------------------- */

static uint32_t g_dk_errors; /* all but the one the self-test provokes */

uint32_t o2n_nvn_dk_errors(void)
{
    return g_dk_errors;
}

/* What a debug build of deko3d reports. */
static void dk_debug(void *user, const char *context, DkResult result, const char *message)
{
    (void)user;
    const uint32_t n = ++g_dk_errors;
    if (n > 64) {
        return;
    }
    O2N_ERR("deko3d: %s: %s (result %d)%s", context ? context : "?", message ? message : "?",
            (int)result, n < 64 ? "" : "; later deko3d errors are counted only");
}

/* A release build of deko3d has one way to report any error, also those its
   functions could return (dkMemBlockCreate never gives NULL):
   diagAbortWithResult, which must not return. With a guard armed on the
   thread, the runtime's diagAbortWithResult jumps back to it, so the call
   fails and the service goes on. That may skip deko3d's frames: it is built
   without exceptions, and no object with a destructor lives across an error
   in its entry points, so at most the object being made is lost. Without a
   guard the thread stops there, and the log says so. */
typedef struct NvnGuard {
    struct NvnGuard *prev;
    jmp_buf back;
} NvnGuard;

static NvnGuard *volatile g_guard; /* the innermost */
static void *g_guard_tls;          /* its thread */
static volatile uint32_t g_guard_rc;
static uint32_t g_guard_hits;
static void *g_stall_tls; /* the stall probe's thread, which has none (o2n_nvn_stall_probe) */

/* While the self-test at boot provokes an error: it is logged as that, and
   is none of the GPU errors. */
static bool g_guard_expected;
static uint32_t g_guard_expected_hits;

/* The record in replay, for the log when a guard is hit in a submit. */
static volatile uint32_t g_rec_op;
static volatile uint64_t g_rec_index;
/* The game's address of a record less the one in the replay's window
   (replay_walk): the flight recorder keeps the game's. */
static intptr_t g_rec_delta;

static inline void guard_arm(NvnGuard *g)
{
    g->prev = g_guard;
    g_guard_tls = armGetTls();
    g_guard = g;
}

/* if (GUARD_TRY(&g)) { an error came, the guard is off again }
   ... calls that can fail ...
   GUARD_END(&g);
   Macros, as setjmp has to be called in the function that stays on the
   stack. */
#define GUARD_TRY(g) (guard_arm(g), setjmp((g)->back))
#define GUARD_END(g) (g_guard = (g)->prev)

/* The module of deko3d's results (0x367, 0x767 in logs). */
#define DK_RESULT_MODULE 359u

/* An abort of any other module, which is libnx (0x1959: newlib asked for the
   thread's block, and it is not one). No guard may take it: jumping out of
   newlib or a runtime lock leaves it locked, and the next call on it waits
   for good. So the game stops, and the log has the thread's TLS and block. */
static void __attribute__((noreturn)) abort_not_deko3d(Result res, uint64_t ret)
{
    void *const tls = armGetTls();
    const uint64_t tls_addr = (uint64_t)(uintptr_t)tls;
    const uint64_t *block = (const uint64_t *)(uintptr_t)(tls_addr + 0x1e0);
    u64 tid = 0;
    u32 page = 0;
    MemoryInfo mem = {0};
    char from[48];
    svcGetThreadId(&tid, CUR_THREAD_HANDLE);
    svcQueryMemory(&mem, &page, tls_addr);
    o2n_gate_describe(ret, from, sizeof(from));
    O2N_ERR("libnx: error 0x%x (module %u, %u) on thread %lu (TLS 0x%lx%s) from %s: the game "
            "stops here. The thread's block reads %016lx %016lx %016lx %016lx, its TLS page is "
            "0x%lx+0x%lx of type 0x%x",
            res, R_MODULE(res), R_DESCRIPTION(res), LU(tid), LU(tls_addr),
            tls == g_guard_tls ? ", the guarded graphics service" : "", from,
            LU(block[0]), LU(block[1]), LU(block[2]),
            LU(block[3]), LU(mem.addr), LU(mem.size), mem.type);
    o2n_gate_log_backtrace(O2N_LOG_ERROR, (uint64_t)(uintptr_t)__builtin_frame_address(0));
    o2n_gate_stop_what(O2N_STOP_BREAK, res, tls_addr, ret, "libnx error on a runtime thread");
    o2n_gate_park();
}

void diagAbortWithResult(Result res)
{
    static uint32_t told;
    const uint64_t ret = (uint64_t)(uintptr_t)__builtin_return_address(0);
    if (R_MODULE(res) != DK_RESULT_MODULE) {
        abort_not_deko3d(res, ret);
    }
    if (told < 4 && !g_guard_expected) {
        /* No message comes with it: the calls (o2n+ offsets, for addr2line on
           the game front's ELF) have to tell which check it was. */
        told++;
        char from[48];
        o2n_gate_describe(ret, from, sizeof(from));
        O2N_ERR("deko3d: error 0x%x, raised by %s and called through:", res, from);
        o2n_gate_log_backtrace(O2N_LOG_ERROR, (uint64_t)(uintptr_t)__builtin_frame_address(0));
    }
    void *const tls = armGetTls();
    NvnGuard *g = g_guard;
    if (g && g_guard_tls == tls) {
        g_dk_errors += !g_guard_expected;
        g_guard_rc = res;
        g_guard = g->prev;
        longjmp(g->back, 1);
    }
    O2N_ERR("deko3d: error 0x%x where none can be caught; it ends %s", res,
            tls == g_stall_tls ? "the stall probe's thread (the probe has no result)"
                               : "the service thread for graphics");
    for (;;) {
        svcSleepThread(1000000000ll);
    }
}
