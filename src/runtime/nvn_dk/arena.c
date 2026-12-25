/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- the GPU arena ---------------------------------------------------------------
 *
 * Large allocations of deko3d, the movie decoder and the command recorder:
 * pages of their own behind the runtime's heap, which grow and shrink with
 * SetHeapSize. Only with lazy memory, as the game has that end of the heap
 * otherwise. Any thread allocates and frees. The slab has a lock of its own
 * for that; the one here is held while the size changes, and is a spin lock
 * as game threads come here too. */
static struct {
    O2nSlab slab;
    O2nSpin lock;
    bool up; /* the slab is set up, for good */
} g_arena = {.lock = O2N_SPIN_INIT};

static bool arena_up(void)
{
    return __atomic_load_n(&g_arena.up, __ATOMIC_ACQUIRE);
}

/* The bytes the system gave for it; what of them is in use. */
static uint64_t arena_size(void)
{
    return (uint64_t)RLX(g_arena.slab.pages) * O2N_SLAB_PAGE;
}

static uint64_t arena_in_use(void)
{
    return arena_up() ? RLX(g_arena.slab.in_use) : 0;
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

/* Under the lock: at least `need` bytes more at the arena's end. */
static bool arena_extend(size_t need)
{
    const uint64_t was = arena_size();
    if (!__atomic_load_n(&g_o2n_gate.lazy, __ATOMIC_ACQUIRE) || need > GPU_ARENA_MAX - was) {
        return false;
    }
    /* The limit is a whole number of steps, so rounding up stays below it. */
    const uint64_t size = was + O2N_ALIGN_UP((uint64_t)need, GPU_ARENA_STEP);
    uint8_t *start;
    const Result rc = arena_heap(size, &start);
    if (R_FAILED(rc)) {
        O2N_ERR("NVN: GPU arena: the heap could not grow to 0x%lx bytes: SetHeapSize gave 0x%x",
                LU(g_o2n_gate.heap_reserve + size), rc);
        return false;
    }
    if (g_arena.up) {
        if (!o2n_slab_grow(&g_arena.slab, size)) {
            return false;
        }
    } else {
        if (!o2n_slab_init(&g_arena.slab, start, size)) {
            return false;
        }
        /* From here on other threads use the slab without the lock. */
        __atomic_store_n(&g_arena.up, true, __ATOMIC_RELEASE);
    }
    O2N_INFO("NVN: the GPU arena now ends at %lu MiB, base 0x%lx (until here %lu KiB in use, %lu "
             "KiB at the most; a request of 0x%lx bytes made it grow)",
             LU(size >> 20), LU((uintptr_t)start), LU(g_arena.slab.in_use >> 10),
             LU(g_arena.slab.peak >> 10), LU(need));
    return true;
}

/* From the arena as large as it is now. */
static void *arena_try(size_t align, size_t size)
{
    return arena_up() ? o2n_slab_alloc(&g_arena.slab, align, size) : NULL;
}

/* Only a request that does not fit takes the lock. The slab aligns to its
   pages at the most. align 0: the caller names none. */
void *o2n_gpu_arena_alloc(size_t align, size_t size)
{
    if (!size || align > O2N_SLAB_PAGE) {
        return NULL;
    }
    const size_t to = align ? align : 16;
    void *mem = arena_try(to, size);
    if (!mem) {
        o2n_spin_lock(&g_arena.lock);
        mem = arena_try(to, size); /* another thread may just have made it larger */
        if (!mem && arena_extend(size)) {
            mem = arena_try(to, size);
        }
        o2n_spin_unlock(&g_arena.lock);
    }
    return mem;
}

/* Under the lock: the slab gave up what is above `left`, and the heap follows.
   The slab comes first, or a thread could still get a page that goes. */
static void arena_cut(uint64_t was, uint64_t left)
{
    uint8_t *start;
    const Result rc = arena_heap(left, &start);
    if (R_FAILED(rc)) {
        o2n_slab_grow(&g_arena.slab, was); /* still there */
        O2N_ERR("NVN: GPU arena: its unused end stays: SetHeapSize(0x%lx) gave 0x%x",
                LU(g_o2n_gate.heap_reserve + left), rc);
        return;
    }
    O2N_INFO("NVN: GPU arena %lu MiB, %lu MiB given back (%lu KiB in use)", LU(left >> 20),
             LU((was - left) >> 20), LU(g_arena.slab.in_use >> 10));
}

/* What is free at the arena's end goes back to the system, in whole
   GPU_ARENA_STEPs: for when a large user has gone. */
void o2n_gpu_arena_trim(void)
{
    if (!arena_up()) {
        return;
    }
    o2n_spin_lock(&g_arena.lock);
    const uint64_t was = arena_size(), left = o2n_slab_trim(&g_arena.slab, GPU_ARENA_STEP);
    if (left < was) {
        arena_cut(was, left);
    }
    o2n_spin_unlock(&g_arena.lock);
}

bool o2n_gpu_arena_owns(const void *p)
{
    return p && arena_up() && o2n_slab_owns(&g_arena.slab, p);
}

bool o2n_gpu_arena_free(void *p)
{
    return arena_up() && o2n_slab_free(&g_arena.slab, p);
}

/* Where the command recorder writes on when the game's command memory is
   full (o2n/nvn_cmd.h, nvn_command_ask), SPILL_CAP blocks at a time at most.
   Game threads call these, so mostly just the slab's spin lock: a kernel
   call only where the arena has to grow. */
#define SPILL_CAP 32768u /* 32 MiB */
static struct {
    uint32_t now, most; /* blocks out, and the most at a time so far: for the log */
} g_spill;

static void spill_peak_note(uint32_t live)
{
    uint32_t top = RLX(g_spill.most);
    while (live > top) { /* a failed exchange reads top again */
        if (__atomic_compare_exchange_n(&g_spill.most, &top, live, true, __ATOMIC_RELAXED,
                                        __ATOMIC_RELAXED)) {
            return;
        }
    }
}

/* A block is counted before it exists, so that no two threads take the last
   place under the cap. */
static void *spill_take(void)
{
    const uint32_t n = __atomic_add_fetch(&g_spill.now, 1, __ATOMIC_RELAXED);
    if (n <= SPILL_CAP) {
        void *const block = o2n_gpu_arena_alloc(16, O2N_NVN_SPILL_BLOCK);
        if (block) {
            spill_peak_note(n);
            return block;
        }
    }
    __atomic_sub_fetch(&g_spill.now, 1, __ATOMIC_RELAXED);
    return NULL;
}

static void spill_give(void *block)
{
    if (o2n_gpu_arena_free(block)) {
        __atomic_sub_fetch(&g_spill.now, 1, __ATOMIC_RELAXED);
    }
}

/* The recorder tests its allocation function before it uses any of the three,
   so that one comes last. */
void o2n_gpu_arena_spill_hooks(void)
{
    g_o2n_nvn_rec.block_ours = o2n_gpu_arena_owns;
    g_o2n_nvn_rec.block_give = spill_give;
    __atomic_store_n(&g_o2n_nvn_rec.block_take, spill_take, __ATOMIC_RELEASE);
}

/* --- memory for deko3d ------------------------------------------------------------ */

/* The scratch of the two big-scratch queues, which deko3d allocates in
   dkQueueCreate, gets addresses of its own in the side range of lazy memory:
   its memory goes back when the queue does. In the arena, whatever was
   allocated behind it since would keep it. The first tier's scratch goes to
   the start of the range, the second's to the rest. */
#define SIDE_FIRST MIB(16)
#define SIDE_MIN MIB(2) /* the queue's other allocations are smaller */
#define SIDE_PAGE 0x10000u
static struct {
    int32_t making;     /* the tier dkQueueCreate makes a queue for now; -1: none */
    uint64_t mapped[2]; /* bytes in each tier's place, 0: free */
} g_side = {.making = -1};

static uint64_t side_place(uint32_t tier)
{
    return g_o2n_gate.lazy_side + (tier ? SIDE_FIRST : 0);
}

/* For an allocation in that call; NULL: not from here. */
static void *side_alloc(size_t align, size_t need)
{
    const int32_t tier = g_side.making;
    if (tier < 0 || tier > 1 || need < SIDE_MIN || align > SIDE_PAGE) {
        return NULL;
    }
    const uint64_t size = O2N_ALIGN_UP((uint64_t)need, (uint64_t)SIDE_PAGE);
    if (g_side.mapped[tier] || !g_o2n_gate.lazy_side ||
        size > (tier ? O2N_SIDE_SIZE - SIDE_FIRST : SIDE_FIRST)) {
        return NULL;
    }
    const uint64_t at = side_place((uint32_t)tier);
    const uint32_t rc = o2n_commit_svc_map(at, size);
    if (rc) {
        O2N_ERR("NVN: no memory for big-scratch work: %lu MiB from svcMapPhysicalMemory gave 0x%x",
                LU(size >> 20), rc);
        return NULL;
    }
    g_side.mapped[tier] = size;
    return (void *)(uintptr_t)at;
}

/* True if p is one of the two: its memory is given back. */
static bool side_free(const void *p)
{
    uint32_t t = 0;
    while (t < 2 && !(g_side.mapped[t] && side_place(t) == (uint64_t)(uintptr_t)p)) {
        t++;
    }
    if (t == 2) {
        return false;
    }
    const uint32_t rc = o2n_commit_svc_unmap(side_place(t), g_side.mapped[t]);
    if (!rc) {
        O2N_INFO("NVN: returned %lu MiB that shaders with big scratch had used",
                 LU(g_side.mapped[t] >> 20));
        g_side.mapped[t] = 0;
    } else {
        O2N_ERR("NVN: big-scratch memory: svcUnmapPhysicalMemory gave 0x%x; this slot is not "
                "used again",
                rc);
    }
    return true;
}

static uint64_t g_dk_allocs; /* blocks deko3d ever asked for, from any thread (dk_clear_check) */

/* deko3d's allocator: scratch in the side range, what is large in the arena,
   the rest and what fits in neither on the runtime's heap. *mem stays as it
   is if there is none. */
static DkResult dk_alloc(void *user, size_t align, size_t size, void **mem)
{
    (void)user;
    void *got = side_alloc(align, size);
    if (!got && size >= BIG_ALLOC) {
        got = o2n_gpu_arena_alloc(align, size);
    }
    if (!got) {
        got = memalign(align > 16 ? align : 16, size);
    }
    if (got) {
        *mem = got;
        __atomic_add_fetch(&g_dk_allocs, 1, __ATOMIC_RELAXED);
    } else {
        O2N_ERR("NVN: could not get 0x%lx bytes for deko3d", LU(size));
    }
    return got ? DkResult_Success : DkResult_OutOfMemory;
}

static void dk_free(void *user, void *mem)
{
    (void)user;
    if (!side_free(mem) && !o2n_gpu_arena_free(mem)) {
        free(mem);
    }
}

/* --- deko3d's errors ---------------------------------------------------------------- */

static uint32_t g_dk_errors; /* those of a debug build, and those a guard caught */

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
    O2N_ERR("deko3d: %s reports: %s (result %d)%s", context ? context : "?",
            message ? message : "?", (int)result,
            n < 64 ? "" : "; later deko3d errors are counted only");
}

/* A release build of deko3d has one way to report any error, also those its
   functions could return (dkMemBlockCreate never gives NULL):
   diagAbortWithResult, which must not return. With a guard armed on the
   thread, the runtime's diagAbortWithResult jumps back to it, so the call
   fails and the service goes on. That may skip deko3d's frames: it is built
   without exceptions, and no object with a destructor lives across an error
   in its entry points, so at most the object being made is lost. Without a
   guard the thread stops there, and the log says so. */
typedef struct NvnGuard NvnGuard;
struct NvnGuard {
    jmp_buf back;
    NvnGuard *outer; /* the one that counts again after this */
};

/* The innermost guard that is armed. volatile: another thread and the
   exception path read it too. */
static NvnGuard *volatile g_guard;
static void *g_guard_tls; /* the thread that armed it: the graphics service */
static void *g_stall_tls; /* the stall probe's thread */

/* What guards caught. While the self-test at boot provokes an error (wanted),
   that is logged as such, and is none of the GPU errors. */
static struct {
    volatile Result last; /* set before the jump, read after it */
    uint32_t hits;        /* without the provoked ones, */
    uint32_t wanted_hits; /* which are these */
    bool wanted;
} g_caught;

/* The record in replay, for the log when a guard is hit in a submit or the GPU
   faults: volatile, as a jump out of deko3d comes back past the replay. */
static volatile struct {
    uint64_t index; /* in its queue */
    uint32_t op;
} g_rec_now;

static inline void rec_now(uint32_t op, uint64_t index)
{
    g_rec_now.op = op;
    g_rec_now.index = index;
}

static inline void guard_arm(NvnGuard *g)
{
    g->outer = g_guard;
    g_guard_tls = armGetTls();
    g_guard = g;
}

/* if (GUARD_TRY(&g)) { an error came, the guard is off again }
   ... calls that can fail ...
   GUARD_END(&g);
   Macros, as setjmp has to be called in the function that stays on the
   stack. A local that is set after GUARD_TRY and read once an error came has
   to be volatile. */
#define GUARD_TRY(g) (guard_arm(g), setjmp((g)->back))
#define GUARD_END(g) (g_guard = (g)->outer)

/* An error that comes through diagAbortWithResult: who raised it, and the
   frame its calls are followed from. */
typedef struct {
    Result res;
    uint64_t caller, frame;
    char from[48]; /* the caller in words: an o2n+ offset, for addr2line on the game front's ELF */
} Abort;

/* An abort that is not deko3d's, so libnx's (0x1959: newlib asked for the
   thread's block, and it is not one). No guard may take it: jumping out of
   newlib or a runtime lock leaves it locked, and the next call on it waits
   for good. So the game stops, and the log has the thread's TLS and block. */
static __attribute__((noreturn)) void abort_stop_game(const Abort *a)
{
    const uint64_t tls = (uint64_t)(uintptr_t)armGetTls();
    const uint64_t *block = (const uint64_t *)(uintptr_t)(tls + 0x1e0);
    u64 thread = 0;
    u32 page = 0;
    MemoryInfo mem = {0};
    svcGetThreadId(&thread, CUR_THREAD_HANDLE);
    svcQueryMemory(&mem, &page, tls);
    O2N_ERR("libnx: error 0x%x (module %u, %u) on thread %lu (TLS 0x%lx%s) from %s: the game "
            "stops here. The thread's block reads %016lx %016lx %016lx %016lx, its TLS page is "
            "0x%lx+0x%lx of type 0x%x",
            a->res, R_MODULE(a->res), R_DESCRIPTION(a->res), LU(thread), LU(tls),
            tls == (uint64_t)(uintptr_t)g_guard_tls ? ", the guarded graphics service" : "",
            a->from, LU(block[0]), LU(block[1]), LU(block[2]), LU(block[3]), LU(mem.addr),
            LU(mem.size), mem.type);
    o2n_gate_log_backtrace(O2N_LOG_ERROR, a->frame);
    o2n_gate_stop_what(O2N_STOP_BREAK, a->res, tls, a->caller,
                       "libnx error on a runtime thread");
    o2n_gate_park(); /* the game stops, but this thread must not return */
}

/* deko3d's error in the hands of the innermost guard, which is off then. */
static __attribute__((noreturn)) void abort_catch(NvnGuard *g, Result res)
{
    g_dk_errors += !g_caught.wanted;
    g_caught.last = res;
    g_guard = g->outer;
    longjmp(g->back, 1);
}

/* The runtime's own, in place of libnx's: deko3d and libnx end here. */
void diagAbortWithResult(Result res)
{
    enum { DK_RESULT_MODULE = 359 }; /* 0x367, 0x767 in logs */
    static uint32_t told;
    Abort a = {.res = res,
               .caller = (uint64_t)(uintptr_t)__builtin_return_address(0),
               .frame = (uint64_t)(uintptr_t)__builtin_frame_address(0)};
    o2n_gate_describe(a.caller, a.from, sizeof(a.from));
    if (R_MODULE(res) != DK_RESULT_MODULE) {
        abort_stop_game(&a);
    }
    if (told < 4 && !g_caught.wanted) {
        /* No message comes with it: the calls have to tell which check it
           was. */
        told++;
        O2N_ERR("deko3d: error 0x%x, raised by %s and called through:", res, a.from);
        o2n_gate_log_backtrace(O2N_LOG_ERROR, a.frame);
    }
    /* A guard is good on the thread that armed it only: a jump from another
       would end up in that one's stack. */
    void *const tls = armGetTls();
    if (g_guard && g_guard_tls == tls) {
        abort_catch(g_guard, res);
    }
    O2N_ERR("deko3d: error 0x%x where none can be caught; it ends %s", res,
            tls == g_stall_tls ? "the stall probe's thread (the probe has no result)"
                               : "the service thread for graphics");
    while (true) {
        svcSleepThread(1000000000);
    }
}
