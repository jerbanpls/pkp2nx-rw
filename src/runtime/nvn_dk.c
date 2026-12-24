/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */

/* NVN on deko3d: all that runs on the graphics service thread, which is a
   libnx thread and may use libnx, newlib and IPC. nvn.c has the game's side.

   In the order of the file: memory (blocks over the game's pools, made and
   mapped at their first use by the GPU, which cannot fault pages in), shaders
   from the game's pack, textures, the state each draw needs, the replay of
   recorded commands into deko3d, windows and presents, syncs, the service
   calls, and the reports.

   With lazy memory deko3d's big allocations come from the GPU arena, as the
   runtime's heap is too small for them.

   MIT: gpu_pool_premap came from P4rfa1t/Ounce2NX 7a5d1d2 (Copyright (c) 2026
   Ounce2NX contributors). That section has been written new since. */

#include <switch.h>
#include <malloc.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <deko3d.h>

/* the build makes these two from src/runtime/pictures */
#include "loading_dark_bin.h"
#include "loading_light_bin.h"

/* this folder */
#include "nvn_premap.h"
#include "nvn_priv.h"

/* memory and the game's kernel calls */
#include "o2n/arena.h"
#include "o2n/commit.h"
#include "o2n/commit_boot.h"
#include "o2n/gate.h"
#include "o2n/giveback.h"
#include "o2n/gpumap.h"
#include "o2n/heapalias.h"
#include "o2n/reclaim.h"
#include "o2n/slab.h"
#include "o2n/zram.h"

/* NVN's data and the shader pack */
#include "o2n/codec.h"
#include "o2n/dksh_edit.h"
#include "o2n/dither.h"
#include "o2n/nvn_fmt.h"
#include "o2n/nvn_pack.h"
#include "o2n/nvn_vmap.h"
#include "o2n/texkeep.h"

/* presents, their pace and what stands on the screen */
#include "o2n/clearskip.h"
#include "o2n/fpsblock.h"
#include "o2n/frametimes.h"
#include "o2n/gfx.h"
#include "o2n/loading.h"
#include "o2n/lsfg.h"
#include "o2n/pgate.h"
#include "o2n/rpace.h"
#include "o2n/textdraw.h"

/* reports */
#include "o2n/bisect.h"
#include "o2n/cpuload.h"
#include "o2n/diagfile.h"
#include "o2n/gamelog.h"
#include "o2n/log.h"
#include "o2n/passtime.h"
#include "o2n/stall.h"

/* the rest of the runtime */
#include "o2n/boot.h"
#include "o2n/config.h"
#include "o2n/ipc.h"
#include "o2n/loader.h"
#include "o2n/romfs_io.h"
#include "o2n/romfs_start.h"
#include "o2n/strip_file.h"
#include "o2n/util.h"

#define KIB(n) ((n) * 1024u)
#define MIB(n) ((n) * 1048576ull)

/* The swapchain images' size. */
#define SC_WIDTH O2N_OUTPUT_WIDTH
#define SC_HEIGHT O2N_OUTPUT_HEIGHT
/* Shader code memory: blocks of CODE_BLOCK are added while shaders load. They
   are small so that the game's pools can use what shaders do not need. A
   shader over CODE_BLOCK has a block to itself. */
#define CODE_BLOCK (4u << 20)
#define CODE_SHADER_MAX (64u << 20)
#define CODE_ARENAS 64
#define SUPPORT_SIZE 0x1000u

/* Memory behind the deko3d queues: scratch, commands and code. deko3d asks for
   it bit by bit and we commit GPU_ARENA_STEP at a time, because the game loses
   every byte committed here. */
#define BIG_ALLOC KIB(256) /* from this size on an allocation is the arena's */
#define GPU_ARENA_MAX MIB(512)
#define GPU_ARENA_STEP MIB(8)

/* Scratch per warp (GPU local memory). A queue reserves its value for all 256
   warps of the Switch 1, and a shader that uses more than its queue reserved
   writes into another warp's scratch, so the size is checked first
   (load_shader).
     first queue   what the pack's largest graphics module states
                   (O2N_PACK_SCRATCH_SET in nvn_pack.h), at most
                   QUEUE_SCRATCH_CEIL (32 MiB in total); QUEUE_SCRATCH_DEFAULT
                   (26 MiB) for a pack that states nothing
     other queues  SMALL_SCRATCH_PER_WARP (2 MiB): these copy and signal; a
                   draw that needs more is skipped with a log line
     big_dispatch  BIG_SCRATCH_MID or BIG_SCRATCH_MAX, on an extra queue made
                   when the first compute shader needs it
   tools/host/o2n_shpack.py has the same numbers: change both. */
#define SMALL_SCRATCH_PER_WARP KIB(8)
#define QUEUE_SCRATCH_DEFAULT KIB(104)
#define QUEUE_SCRATCH_CEIL KIB(128)
#define BIG_SCRATCH_MID (0x10000u)
#define BIG_SCRATCH_MAX (0x100000u)
#define SCRATCH_ALIGNED(x) ((x) % DK_PER_WARP_SCRATCH_MEM_ALIGNMENT == 0)
_Static_assert(SCRATCH_ALIGNED(QUEUE_SCRATCH_DEFAULT) && SCRATCH_ALIGNED(QUEUE_SCRATCH_CEIL) &&
                   SCRATCH_ALIGNED(SMALL_SCRATCH_PER_WARP) && SCRATCH_ALIGNED(BIG_SCRATCH_MID) &&
                   SCRATCH_ALIGNED(BIG_SCRATCH_MAX),
               "scratch align");

/* Command memory of a deko3d queue: compute jobs (near 1 KiB each), fences and
   waits. It must not run out inside a submit: deko3d 0.5.0 then flushes, and
   reports "out of memory" if the flush gives nothing back. So a queue flushes
   only with its whole ring in flight; these sizes hold about 2000 jobs on the
   first queue and 250 on the others. */
#define QUEUE_CMDMEM (2u << 20)
#define SMALL_QUEUE_CMDMEM (256u << 10)
_Static_assert(QUEUE_CMDMEM % DK_MEMBLOCK_ALIGNMENT == 0 &&
                   SMALL_QUEUE_CMDMEM % DK_MEMBLOCK_ALIGNMENT == 0,
               "cmdmem align");

/* First queue's scratch per warp. pack_open sets it before any queue exists;
   it never changes after that. */
static uint32_t g_queue_scratch = QUEUE_SCRATCH_DEFAULT;
/* Largest graphics scratch the opened pack parts state; 0 before any is open. */
static uint32_t g_pack_gfx_scratch;

/* Service thread only: goes up when any program is loaded, fails or is freed.
   While it stands still, a queue need not check its bound programs again
   (draw_ready). */
static uint32_t g_prog_gen;

/* What a call that could not be done returns. */
static const Result k_fail = MAKERESULT(Module_Libnx, LibnxError_BadInput);

/* The setter of an option that boot.c hands over once, before the game has a
   device. */
#define BOOT_OPTION(setter, type, var)                                                             \
    void setter(type value)                                                                        \
    {                                                                                              \
        var = value;                                                                               \
    }

/* The same for one that is on unless `off` says so. */
#define BOOT_SWITCH(setter, off)                                                                   \
    void setter(bool on)                                                                           \
    {                                                                                              \
        off = !on;                                                                                 \
    }

/* A line that is logged at its first time only: an error, or information. */
#define ONCE(...) ONCE_WITH(O2N_ERR, __VA_ARGS__)
#define ONCE_INFO(...) ONCE_WITH(O2N_INFO, __VA_ARGS__)
#define ONCE_WITH(LOG, ...)                                                                        \
    do {                                                                                           \
        static bool seen_;                                                                         \
        if (seen_)                                                                                 \
            break;                                                                                 \
        seen_ = true;                                                                              \
        LOG(__VA_ARGS__);                                                                          \
    } while (0)

/* A counter another thread may write, and a value for %lu and %lx. */
#define RLX(v) __atomic_load_n(&(v), __ATOMIC_RELAXED)
#define LU(v) ((unsigned long)(v))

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

/* --- submissions the GPU driver does not take at once --------------------------------
 *
 * "Not now" is a valid answer to a submission: Busy as the result, or 2 or 3
 * in the flags word of the request, where 1 means that it failed. What the
 * Switch 1 SDK does about it: restore the flags, wait 100 us and send the
 * request again, as 0x1C instead of 0x1B, for as long as it takes. libnx
 * repeats only after Busy. With any other answer its caller gets an error,
 * and a release deko3d stops there (Queue::flush: "gpu channel kickoff
 * failed, but no error was reported"). A game would then lose the end of its
 * submit, the fence of the frame and the present, and never get out of its
 * wait for that fence. Hence the wrapper around libnx's submission ioctl
 * (app/Makefile), which repeats like the SDK. Unlike the SDK it repeats
 * after Timeout too: that is what the driver says to a long list when the
 * GPU has not finished the last one (2048 entries fit a channel's queue, and
 * each indirect draw uses two). It gives up after KICK_WAIT_NS, and
 * guard_log then says so.
 *
 * Only the service thread submits, so this runs there. The one exception is
 * the stall probe, whose thread has its own queue; nothing is counted then. */
#define KICK_WAIT_NS 2000000000ull
#define KICK_SUBMIT 0x1Bu
#define KICK_RETRY 0x1Cu
static uint32_t g_kick_again = KICK_RETRY; /* KICK_SUBMIT for a driver without that request */
static uint32_t g_kick_busy;               /* submissions not taken at once */
static uint64_t g_kick_busy_ticks;         /* until each was, or was given up */
/* The last one that failed, and how many. */
static uint32_t g_kick_rc, g_kick_status, g_kick_entries, g_kick_flags, g_kick_n;

/* gpu_kick_split: parts of KICK_ENTRIES, see __wrap_nvGpuChannelAppendEntry. */
#define KICK_ENTRIES 512u
static bool g_kick_split;
static uint32_t g_kick_parts;

BOOT_OPTION(o2n_nvn_set_kick_split, bool, g_kick_split)

/* The request's argument, as the driver has it. */
typedef struct {
    u64 gpfifo;
    u32 num_entries, flags; /* flags: the driver's status after the call */
    nvioctl_fence fence;
} KickArg;

static bool kick_busy(Result rc, u32 status)
{
    if (status == 2 || status == 3) {
        return true;
    }
    return R_MODULE(rc) == Module_LibnxNvidia &&
           (R_DESCRIPTION(rc) == LibnxNvidiaError_Busy ||
            R_DESCRIPTION(rc) == LibnxNvidiaError_Timeout);
}

/* n: the caller's count, as the driver writes *a too. */
static Result kick_ask(u32 fd, uint32_t request, KickArg *a, const nvioctl_gpfifo_entry *entries,
                       u32 n)
{
    return nvIoctl2(fd, _NV_IOWR(0x48, request, *a), a, entries, n * sizeof(*entries));
}

/* The driver answered "not now" (rc, in *a) to the request `first`: asks
   until it takes it or KICK_WAIT_NS have gone. */
static Result kick_retry(u32 fd, KickArg *a, const KickArg *first,
                         const nvioctl_gpfifo_entry *entries, Result rc)
{
    const Result rc0 = rc;
    const uint32_t status0 = a->flags;
    const uint64_t start = armGetSystemTick();
    uint64_t ticks;
    uint32_t asked = 0;
    do {
        svcSleepThread(100000);
        if (g_kick_again == KICK_RETRY) {
            a->flags = first->flags; /* the rest stays as the driver left it */
        } else {
            *a = *first;
        }
        rc = kick_ask(fd, g_kick_again, a, entries, first->num_entries);
        if (++asked == 1 && g_kick_again == KICK_RETRY && R_FAILED(rc) &&
            a->flags == first->flags && !kick_busy(rc, a->flags)) {
            /* An untouched argument: the driver does not know that request. */
            g_kick_again = KICK_SUBMIT;
            *a = *first;
            rc = kick_ask(fd, KICK_SUBMIT, a, entries, first->num_entries);
        }
        ticks = armGetSystemTick() - start;
    } while (kick_busy(rc, a->flags) && armTicksToNs(ticks) < KICK_WAIT_NS);
    g_kick_busy_ticks += ticks;
    const uint32_t n = ++g_kick_busy;
    const bool taken = R_SUCCEEDED(rc) && (a->flags < 1 || a->flags > 3);
    if (!taken || n <= 4 || !(n & (n - 1))) {
        O2N_INFO("NVN: the GPU driver was busy for a submission (0x%x, flags word %u; %u entries, "
                 "flags 0x%x): %s after %u more requests (0x%x), %lu us (0x%x, flags word %u); so "
                 "far %u such, %lu ms, %u parts of %u entries",
                 rc0, status0, first->num_entries, first->flags, taken ? "taken" : "not taken",
                 asked, g_kick_again, LU(armTicksToNs(ticks) / 1000ull), rc, a->flags,
                 n, LU(armTicksToNs(g_kick_busy_ticks) / 1000000ull), g_kick_parts,
                 KICK_ENTRIES);
    }
    /* Still busy: Timeout, as for the result Busy libnx would ask on for
       ever. */
    return !taken && kick_busy(rc, a->flags)
               ? MAKERESULT(Module_LibnxNvidia, LibnxNvidiaError_Timeout)
               : rc;
}

Result __wrap_nvioctlChannel_KickoffPb(u32 fd, nvioctl_gpfifo_entry *entries, u32 num_entries,
                                       u32 flags, nvioctl_fence *fence_inout)
{
    const KickArg first = {(u64)(uintptr_t)entries, num_entries, flags, *fence_inout};
    KickArg a = first;
    Result rc = kick_ask(fd, KICK_SUBMIT, &a, entries, num_entries);
    if (kick_busy(rc, a.flags)) {
        rc = kick_retry(fd, &a, &first, entries, rc);
    }
    if (R_SUCCEEDED(rc) && a.flags == 1) {
        rc = MAKERESULT(Module_LibnxNvidia, LibnxNvidiaError_InsufficientMemory);
    }
    if (R_SUCCEEDED(rc)) {
        *fence_inout = a.fence;
        return rc;
    }
    g_kick_n++;
    g_kick_rc = rc;
    g_kick_status = a.flags;
    g_kick_entries = num_entries;
    g_kick_flags = flags;
    return rc;
}

/* libnx collects a channel's entries until deko3d flushes, or up to 2040.
   The driver takes them only when all fit into its own queue of 2048, so for
   a full 2041 it has to wait until the GPU has fetched nearly all before,
   and the GPU runs dry meanwhile. With gpu_kick_split they go in parts of
   KICK_ENTRIES, each while the GPU still has work. But never while a fence
   increment waits to go with them (fence_incr): it is counted before the
   entry with its command, and would be handed over without that. */
Result __real_nvGpuChannelAppendEntry(NvGpuChannel *c, iova_t start, size_t num_cmds, u32 flags,
                                      u32 flush_threshold);

Result __wrap_nvGpuChannelAppendEntry(NvGpuChannel *chan, iova_t cmds, size_t count, u32 flags,
                                      u32 threshold)
{
    const bool full = chan->num_entries >= KICK_ENTRIES;
    Result rc = 0;
    if (g_kick_split && full && !chan->fence_incr) {
        rc = nvGpuChannelKickoff(chan);
        g_kick_parts += R_SUCCEEDED(rc);
    }
    return R_FAILED(rc) ? rc : __real_nvGpuChannelAppendEntry(chan, cmds, count, flags, threshold);
}

/* A guard was hit in `what`. */
static void guard_log(const char *what)
{
    const uint32_t desc = R_DESCRIPTION(g_guard_rc);
    if (g_guard_expected) {
        O2N_INFO("deko3d: error 0x%x (deko3d result %u) in %s, which the self-test asked for: no "
                 "GPU error",
                 g_guard_rc, desc, what);
        g_guard_expected_hits++;
        return;
    }
    const uint32_t hits = ++g_guard_hits;
    if (hits <= 16 || !(hits & (hits - 1))) {
        O2N_ERR("deko3d: error 0x%x, by its own count result %u, during %s: that is given up and "
                "the service goes on (number %u)",
                g_guard_rc, desc, what, hits);
    }
    static uint32_t told; /* the submissions that had failed at the last line */
    const uint32_t n = g_kick_n;
    if (n == told || (told >= 4 && (n & (n - 1)))) {
        return;
    }
    told = n;
    O2N_ERR("NVN: a command submission was refused by the GPU driver: result 0x%x (module %u, "
            "description %u), flags word %u, %u entries, flags 0x%x; that makes %u so far",
            g_kick_rc, R_MODULE(g_kick_rc), R_DESCRIPTION(g_kick_rc), g_kick_status,
            g_kick_entries, g_kick_flags, n);
}

/* For the reports about a GPU error (gpu_error_report, gpu_channel_log). */
static void gpu_error_report(void);
static void gpu_error_poll(NvnQueueHost *q, uint64_t rec_lo);
static void gpu_channel_log(const char *who, DkQueue dq);
static uint64_t g_ring_rec_lo[NVN_MAX_QUEUES];
static uint32_t g_fault_reporting; /* one is being written (o2n_nvn_fault_report_wait) */
static uint64_t g_fault_addr;      /* the last page fault, if g_fault_addr_set */
static bool g_fault_addr_set;

/* Where deko3d 0.5.0's Queue has its libnx channel. */
#define DK_QUEUE_CHANNEL_OFFSET 0x18

/* Whether the channel of dq has an error. The event stays signalled, for
   deko3d, which looks at it only once a kickoff fails. */
static bool gpu_channel_signalled(DkQueue dq)
{
    const NvGpuChannel *ch = (const NvGpuChannel *)((uint8_t *)dq + DK_QUEUE_CHANNEL_OFFSET);
    const Handle event = ch->base.has_init ? ch->error_event.revent : 0;
    return event && svcWaitSynchronizationSingle(event, 0) == 0;
}

/* --- checks of the linked deko3d ------------------------------------------------------ */

/* dkCmdBufClear of deko3d 0.5.0 forgets all chunks of a command buffer's
   control memory but the newest; third_party/deko3d has the fix. Fills and
   clears one three times, with 256 fence waits (more than one 1 KiB chunk;
   nothing is submitted): only the first time may take memory. */
static void dk_clear_check(DkDevice dev)
{
    DkCmdBufMaker mk;
    dkCmdBufMakerDefaults(&mk, dev);
    DkCmdBuf cb = dkCmdBufCreate(&mk);
    if (!cb) {
        O2N_ERR("NVN: no command buffer, so clearing one was not checked");
        return;
    }
    DkFence fence;
    memset(&fence, 0, sizeof(fence));
    uint64_t after_first = 0;
    for (uint32_t i = 1; i <= 3 * 256; i++) {
        dkCmdBufWaitFence(cb, &fence);
        if (i % 256 == 0) {
            dkCmdBufClear(cb);
        }
        if (i == 256) {
            after_first = __atomic_load_n(&g_dk_allocs, __ATOMIC_RELAXED);
        }
    }
    const uint64_t more = __atomic_load_n(&g_dk_allocs, __ATOMIC_RELAXED) - after_first;
    dkCmdBufDestroy(cb);
    if (!more) {
        O2N_INFO("NVN: a cleared command buffer uses its control memory again, as it should");
    } else {
        O2N_ERR("NVN: a cleared command buffer does NOT use its control memory again: %lu chunks "
                "were allocated anew (this deko3d lacks the fix in third_party/deko3d, and the "
                "runtime heap will slowly fill)",
                LU(more));
    }
}

/* deko3d 0.5.0 gives the GPU a zcull layer size of 0x10000 for an 8192x8192
   depth target. That method has 16 bits, and the error stops the channel.
   third_party/deko3d puts that right (o2n_dk_extra.cpp). Asks deko3d's own
   function, a method of the device object: size (3 words), image size, layer
   size, zeta type, total. */
extern void _ZN2dk6detail6Device20calcZcullStorageInfoERNS0_16ZcullStorageInfoEjjj13DkImageFormat8DkMsMode(
    DkDevice dev, uint32_t out[7], uint32_t width, uint32_t height, uint32_t depth,
    DkImageFormat format, DkMsMode ms);

static void dk_zcull_check(DkDevice dev)
{
    uint32_t info[7] = {0};
    _ZN2dk6detail6Device20calcZcullStorageInfoERNS0_16ZcullStorageInfoEjjj13DkImageFormat8DkMsMode(
        dev, info, 8192, 8192, 1, DkImageFormat_ZF32, DkMsMode_1x);
    const uint32_t image = info[3], layer = info[4];
    if (layer <= 0xFFFFu) {
        O2N_INFO("NVN: zcull sizes are right (for a depth target of 8192x8192: layer 0x%x, image "
                 "size word 0x%x)",
                 layer, image << 16);
    } else {
        O2N_ERR("NVN: zcull sizes are WRONG: layer 0x%x for a depth target of 8192x8192 (this "
                "deko3d lacks the fix in third_party/deko3d, and the GPU stops when such a target "
                "is bound)",
                layer);
    }
}

/* --- deko3d memory blocks --------------------------------------------------------------- */

/* The GPU driver has no memory left for this process, and the game is being
   stopped (o2n_nv_out_of_memory): it is asked for nothing more. */
static bool g_nv_oom;

/* gpu_pool_premap (below). */
static bool g_premap_on;
static bool g_premap_making; /* a block is made ahead: it may fail */
static bool early_trim(uint32_t frame, uint32_t age);
static bool early_settle(uint32_t slot, bool use);
static void pool_publish_block(uint32_t slot, NvnPoolHost *h, DkMemBlock mb, uint32_t flags);

/* For the address space list: set before a memblock_create for a pool, which
   sets it back to 0. Service thread. */
static uint32_t g_space_pool;
static void space_note_at(uint32_t what, uint32_t slot, uint64_t gpu, uint64_t size, uint64_t ra,
                          bool gone);

/* Asks deko3d for the block, a second time if giving up blocks made ahead that
   nobody has used yet may have left room for it. False: deko3d raised an
   error, which says why itself; *mb is not set then. */
static __attribute__((noinline)) bool memblock_ask(const DkMemBlockMaker *mk, DkMemBlock *mb)
{
    NvnGuard guard;
    if (GUARD_TRY(&guard)) {
        guard_log("dkMemBlockCreate");
        return false;
    }
    DkMemBlock got = dkMemBlockCreate(mk);
    const bool again = !got && !g_premap_making && early_trim(0, 0);
    *mb = again ? dkMemBlockCreate(mk) : got;
    GUARD_END(&guard);
    return true;
}

/* dkMemBlockCreate, but NULL for a failure, as its prototype has it. ra: who
   asked, for the address space list. */
static __attribute__((noinline)) DkMemBlock memblock_make(const DkMemBlockMaker *mk, uint64_t ra)
{
    const uint32_t for_pool = g_space_pool;
    g_space_pool = 0; /* good for one call, however it ends */
    if (__atomic_load_n(&g_nv_oom, __ATOMIC_ACQUIRE)) {
        return NULL;
    }
    if (mk->size & (DK_MEMBLOCK_ALIGNMENT - 1)) {
        /* A release build of deko3d would only say "failed". */
        char who[64];
        o2n_gate_describe(ra, who, sizeof(who));
        O2N_ERR("NVN: refused a memory block of 0x%x bytes, as blocks are made of whole pages; the "
                "caller is %s",
                mk->size, who);
        return NULL;
    }
    DkMemBlock mb;
    if (!memblock_ask(mk, &mb)) {
        return NULL;
    }
    if (mb) {
        space_note_at(O2N_SPACE_BLOCK, for_pool, dkMemBlockGetGpuAddr(mb), dkMemBlockGetSize(mb),
                      ra, false);
        return mb;
    }
    /* A block made ahead may fail; for any other the game is stopped when it
       is the driver's memory that ran out. */
    if (!g_premap_making && o2n_nv_out_of_memory("a deko3d memory block")) {
        __atomic_store_n(&g_nv_oom, true, __ATOMIC_RELEASE);
    }
    return NULL;
}

/* Not inlined: the return address names the caller. */
static __attribute__((noinline)) DkMemBlock memblock_create(const DkMemBlockMaker *mk)
{
    return memblock_make(mk, (uint64_t)(uintptr_t)__builtin_return_address(0));
}

__attribute__((noinline)) DkMemBlock o2n_nvn_memblock(const DkMemBlockMaker *mk)
{
    return memblock_make(mk, (uint64_t)(uintptr_t)__builtin_return_address(0));
}

/* For a memory block of at least this many bytes. */
static DkMemBlockMaker block_maker(uint32_t bytes, uint32_t flags)
{
    const uint32_t rest = DK_MEMBLOCK_ALIGNMENT - 1;
    DkMemBlockMaker maker;
    dkMemBlockMakerDefaults(&maker, g_nvn.dev, (bytes + rest) & ~rest);
    maker.flags = flags;
    return maker;
}

/* Frees a block, if there is one, and forgets it. */
static void block_free(DkMemBlock *mb)
{
    if (*mb) {
        dkMemBlockDestroy(*mb);
        *mb = NULL;
    }
}

/* dkQueueCreate for a queue of the runtime's own, but NULL for a failure:
   deko3d tells of one through diagAbortWithResult. what names the guard. */
static __attribute__((noinline)) DkQueue queue_try(const DkQueueMaker *maker, const char *what)
{
    NvnGuard guard;
    if (GUARD_TRY(&guard)) {
        guard_log(what);
        return NULL;
    }
    const DkQueue made = dkQueueCreate(maker);
    GUARD_END(&guard);
    return made;
}

/* The end of such a queue, if there is one, and of its command buffer. */
static void queue_drop(DkQueue *q, DkCmdBuf *cb)
{
    if (*q) {
        dkQueueDestroy(*q);
        *q = NULL;
    }
    if (*cb) {
        dkCmdBufDestroy(*cb);
        *cb = NULL;
    }
}

/* --- lists and sets of shader keys ---------------------------------------------- */

/* Where key is among the n of list; n: it is not there. */
static uint32_t key_index(const uint64_t *list, uint32_t n, uint64_t key)
{
    uint32_t i = 0;
    while (i < n && list[i] != key) {
        i++;
    }
    return i;
}

/* Copies at most max keys from an option's list; returns how many. */
static uint32_t keys_set(uint64_t *list, uint32_t max, const uint64_t *keys, uint32_t n)
{
    n = n > max ? max : n;
    memcpy(list, keys, n * sizeof(*list));
    return n;
}

/* The first of n records, `stride` bytes each and sorted by the key they
   begin with, that has this key. NULL: none. */
static const void *key_search(const void *recs, uint32_t n, size_t stride, uint64_t key)
{
    const uint8_t *r = recs;
    uint32_t at = 0;
    for (uint32_t end = n; at < end;) {
        const uint32_t mid = at + (end - at) / 2;
        if (*(const uint64_t *)(r + mid * stride) >= key) {
            end = mid;
        } else {
            at = mid + 1;
        }
    }
    r += at * stride;
    return at < n && *(const uint64_t *)r == key ? r : NULL;
}

/* Sets of keys: a table of a power of two, 0 for a free place, that is
   filled to a half at most. */
static inline uint32_t key_home(uint64_t key, uint32_t size)
{
    return (uint32_t)(key ^ key >> 29) & (size - 1);
}

/* The place of key, or the free one where it belongs. */
static uint32_t key_place(const uint64_t *set, uint32_t size, uint64_t key)
{
    uint32_t i = key_home(key, size);
    while (set[i] && set[i] != key) {
        i = (i + 1) & (size - 1);
    }
    return i;
}

/* True: key is new, and in the set now as its *n-th. */
static bool key_add(uint64_t *set, uint32_t size, uint32_t *n, uint64_t key)
{
    if (!key || *n >= size / 2) {
        return false;
    }
    const uint32_t i = key_place(set, size, key);
    if (set[i]) {
        return false;
    }
    set[i] = key;
    ++*n;
    return true;
}

/* --- shader pack ---------------------------------------------------------------- */

/* The game's folder on the SD card: its packs, captures and lists. */
static char g_game_dir[O2N_PATH_MAX];

const char *o2n_nvn_game_dir(void)
{
    return g_game_dir;
}

void o2n_nvn_set_game_dir(const char *path)
{
    snprintf(g_game_dir, sizeof(g_game_dir), "%s", path);
}

/* The path of a file in the game's folder; false: too long. */
static bool game_path(char path[O2N_PATH_MAX], const char *name)
{
    return snprintf(path, O2N_PATH_MAX, "%s/%s", g_game_dir, name) < O2N_PATH_MAX;
}

/* Opens a file that is read in large pieces, each one request to the SD
   card. Through stdio's buffer it would be a request for each KiB, as libnx
   names no block size and newlib then takes 1 KiB: hundreds for the index of
   a pack. */
static FILE *open_unbuffered(const char *path)
{
    FILE *const f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }
    setvbuf(f, NULL, _IONBF, 0);
    return f;
}

/* Logs and captures go to the game's log folder (o2n_log_dir). */
static FILE *log_fopen(const char *name, const char *mode)
{
    char where[O2N_PATH_MAX];
    const int n = snprintf(where, sizeof(where), "%s/%s", o2n_log_dir(), name);
    return n > 0 ? fopen(where, mode) : NULL;
}

/* The log *f, opened when it is first needed; NULL with log_level off, or if
   that fails. */
static FILE *log_lazy(FILE **f, const char *name)
{
    if (!*f && o2n_log_get_level() != O2N_LOG_OFF) {
        *f = log_fopen(name, "w");
    }
    return *f;
}

/* The header that packs and the storage slot table begin with. */
static bool pack_header(FILE *f, const char *magic, O2nPackHeader *h)
{
    return fread(h, sizeof(*h), 1, f) == 1 && memcmp(h->magic, magic, sizeof(h->magic)) == 0;
}

/* The open packs, searched in this order: the fix pack if there is one
   (g_fix_open), whose shaders replace those of the parts, then the parts. */
typedef struct {
    FILE *f;             /* the service thread's */
    char *path;          /* the prefetch thread opens its own */
    O2nPackIndex *index; /* sorted by key */
    uint32_t count;
} PackPart;
static PackPart g_packs[O2N_PACK_PARTS + 1];
static uint32_t g_npacks;
static bool g_fix_open;
static bool g_pack_tried;

static bool from_fix(const PackPart *part)
{
    return g_fix_open && part == g_packs;
}

/* Opens a pack as the next of g_packs. Only the first part has to exist;
   whatever else is wrong is logged for any. */
static bool pack_open_part(const char *path, bool required)
{
    O2nPackHeader h;
    O2nPackIndex *index = NULL;
    FILE *const f = open_unbuffered(path);
    if (!f && required) {
        O2N_ERR("NVN: %s has no shader pack, so the picture stays empty", path);
    }
    if (!f) {
        return false;
    }
    if (!pack_header(f, O2N_PACK_MAGIC, &h) || !h.count || h.count > O2N_PACK_MAX) {
        O2N_ERR("NVN: %s is not a shader pack", path);
        goto bad;
    }
    index = malloc(h.count * sizeof(*index));
    if (!index || fread(index, sizeof(*index), h.count, f) != h.count) {
        O2N_ERR("NVN: could not read the index of shader pack %s (%u entries)", path, h.count);
        goto bad;
    }
    g_packs[g_npacks++] = (PackPart){.f = f, .path = strdup(path), .index = index,
                                     .count = h.count};
    const bool told = h.gfx_scratch & O2N_PACK_SCRATCH_SET;
    const uint32_t scratch = told ? h.gfx_scratch & ~O2N_PACK_SCRATCH_SET : QUEUE_SCRATCH_DEFAULT;
    if (scratch > g_pack_gfx_scratch) {
        g_pack_gfx_scratch = scratch;
    }
    if (!told) {
        O2N_INFO("NVN: %s holds %u shaders; the pack is of an older kind, so 0x%x per warp is "
                 "assumed as graphics scratch",
                 path, h.count, scratch);
    } else {
        O2N_INFO("NVN: %s holds %u shaders, which need up to 0x%x of graphics scratch per warp",
                 path,
                 h.count, scratch);
    }
    return true;
bad:
    free(index);
    fclose(f);
    return false;
}

/* The entry for key in the first pack that has one, and that pack. */
static const O2nPackIndex *pack_find(uint64_t key, PackPart **part)
{
    _Static_assert(offsetof(O2nPackIndex, key) == 0, "key_search");
    for (PackPart *p = g_packs; p < g_packs + g_npacks; p++) {
        const O2nPackIndex *ix = key_search(p->index, p->count, sizeof(*ix), key);
        if (ix) {
            *part = p;
            return ix;
        }
    }
    return NULL;
}

/* The pack may come with corrections of its storage buffer slots, sorted by
   key (nvn_pack.h O2N_SBUF_NAME). */
static O2nSbufEntry *g_sbuf_fix;
static uint32_t g_sbuf_nfix;

/* Its entries and their count; NULL: the file is not one. */
static O2nSbufEntry *sbuf_fix_read(FILE *f, uint32_t *n)
{
    O2nPackHeader h;
    if (!pack_header(f, O2N_SBUF_MAGIC, &h) || h.count > O2N_SBUF_MAX) {
        return NULL;
    }
    *n = h.count;
    O2nSbufEntry *e = malloc(h.count * sizeof(*e) + 1); /* no NULL for an empty table */
    if (e && fread(e, sizeof(*e), h.count, f) != h.count) {
        free(e);
        e = NULL;
    }
    return e;
}

static void sbuf_fix_open(void)
{
    char path[O2N_PATH_MAX];
    FILE *f = NULL;
    if (!game_path(path, O2N_SBUF_NAME)) {
        return;
    }
    if (!(f = open_unbuffered(path))) {
        O2N_INFO("NVN: without %s the storage buffers keep the slots the pack gives them",
                 O2N_SBUF_NAME);
        return;
    }
    uint32_t n = 0;
    g_sbuf_fix = sbuf_fix_read(f, &n);
    fclose(f);
    if (g_sbuf_fix) {
        g_sbuf_nfix = n;
        O2N_INFO("NVN: %s corrects the storage buffer slots of %u shaders", path, n);
    } else {
        O2N_ERR("NVN: %s is left out: it is not a storage slot table", path);
    }
}

/* Corrects a shader that was just made from the pack. */
static void sbuf_fix_apply(NvnShader *s)
{
    _Static_assert(offsetof(O2nSbufEntry, key) == 0, "key_search");
    const O2nSbufEntry *e = key_search(g_sbuf_fix, g_sbuf_nfix, sizeof(*e), s->key);
    const uint32_t n = !e ? 0 : e->n < 16 ? e->n : 16;
    for (uint32_t i = 0; i < n; i++) {
        for (NvnBind *b = s->sbuf; b < s->sbuf + s->nsbuf; b++) {
            if (b->binding == e->pairs[i][0]) {
                b->slot = e->pairs[i][1];
            }
        }
    }
}

/* The scratch of the first queue: what the packs' graphics shaders need. */
static void queue_scratch_set(void)
{
    const uint32_t align = DK_PER_WARP_SCRATCH_MEM_ALIGNMENT;
    const uint32_t want = (g_pack_gfx_scratch + align - 1) & ~(align - 1);
    if (want > QUEUE_SCRATCH_CEIL) {
        g_queue_scratch = QUEUE_SCRATCH_CEIL;
        O2N_ERR("NVN: a graphics shader of the pack wants 0x%x bytes of scratch per warp, more "
                "than the 0x%x the first queue can have; shaders like it stay unloaded",
                want, QUEUE_SCRATCH_CEIL);
    } else {
        g_queue_scratch = want > SMALL_SCRATCH_PER_WARP ? want : SMALL_SCRATCH_PER_WARP;
    }
}

static void warm_read(void);

/* The part of the pack with this number; false: it is not there, and none
   after it is looked for. */
static bool pack_part(uint32_t n)
{
    char path[O2N_PATH_MAX], part[32];
    snprintf(part, sizeof(part), O2N_PACK_PART_FMT, n);
    if (game_path(path, n ? part : O2N_PACK_NAME)) {
        return pack_open_part(path, n == 0);
    }
    O2N_ERR("NVN: the game folder's name leaves no room for the shader pack's path");
    return false;
}

/* Opens the packs and what goes with them, once. */
static void pack_open(void)
{
    if (g_pack_tried) {
        return;
    }
    char fix[O2N_PATH_MAX];
    uint32_t n = 0;
    g_pack_tried = true; /* whatever comes of it */
    sbuf_fix_open();
    warm_read();
    g_fix_open = game_path(fix, O2N_PACK_FIX_NAME) && pack_open_part(fix, false);
    while (n < O2N_PACK_PARTS && pack_part(n)) {
        n++;
    }
    if (g_pack_gfx_scratch) {
        queue_scratch_set();
    }
}

/* Options about single shaders, set at boot before the game has a device. */

/* shader_swap (game.ini): the game's shader `from` is loaded as the pack's
   module `to`. */
static uint32_t g_nswap;
static uint64_t g_swap_to[O2N_SHADER_SWAP_MAX];
static uint64_t g_swap_from[O2N_SHADER_SWAP_MAX];

void o2n_nvn_set_shader_swaps(const uint64_t *from, const uint64_t *to, uint32_t n)
{
    (void)keys_set(g_swap_to, O2N_SHADER_SWAP_MAX, to, n);
    g_nswap = keys_set(g_swap_from, O2N_SHADER_SWAP_MAX, from, n);
}

/* The key in the pack for the game's shader key. */
static uint64_t swap_key(uint64_t key)
{
    const uint32_t i = key_index(g_swap_from, g_nswap, key);
    return i < g_nswap ? g_swap_to[i] : key;
}

/* shader_depth_off (o2n/config.h): pixel shaders that are to write no depth. */
static uint64_t g_depth_off[O2N_SHADER_DEPTH_OFF_MAX];
static uint32_t g_ndepth_off;

void o2n_nvn_set_shader_depth_off(const uint64_t *keys, uint32_t n)
{
    g_ndepth_off = keys_set(g_depth_off, O2N_SHADER_DEPTH_OFF_MAX, keys, n);
}

/* --- shader code memory ----------------------------------------------------------- */

typedef struct {
    DkMemBlock mb;
    uint32_t size, used; /* bytes */
} CodeBlock;
static CodeBlock g_code[CODE_ARENAS];
static uint32_t g_ncode;
static int32_t g_code_cur = -1; /* the block that takes shaders now, -1: none */

/* Adds a block of `size` bytes, for one shader alone or for many. Returns
   its index, -1 if there is no memory or no place for it. */
static int32_t code_block(uint32_t size, bool alone)
{
    static uint64_t all; /* never freed but with the device */
    if (g_ncode == CODE_ARENAS) {
        ONCE("NVN: shader code memory full (%u blocks)", CODE_ARENAS);
        return -1;
    }
    const DkMemBlockMaker maker =
        block_maker(size, DkMemBlockFlags_Code | DkMemBlockFlags_CpuUncached |
                              DkMemBlockFlags_GpuCached);
    CodeBlock *const b = &g_code[g_ncode];
    *b = (CodeBlock){.mb = memblock_create(&maker), .size = size};
    if (!b->mb) {
        ONCE("NVN: could not make a block of %u KiB for shader code", size >> 10);
        return -1;
    }
    all = g_ncode ? all + size : size;
    O2N_INFO("NVN: shader code block %u (%u KiB%s; %lu KiB in all)", g_ncode + 1, size >> 10,
             alone ? ", one shader" : "", LU(all >> 10));
    return (int32_t)g_ncode++;
}

/* Memory for size bytes of code: at *off of *mb, for good. The GPU fetches
   past a shader's end, so a block's last DK_SHADER_CODE_UNUSABLE_SIZE bytes
   take none. */
static bool code_alloc(uint32_t size, DkMemBlock *mb, uint32_t *off)
{
    size = (size + DK_SHADER_CODE_ALIGNMENT - 1) & ~(DK_SHADER_CODE_ALIGNMENT - 1);
    const uint32_t need = size + DK_SHADER_CODE_UNUSABLE_SIZE;
    if (need > CODE_SHADER_MAX) {
        return false;
    }
    int32_t at = g_code_cur;
    if (at < 0 || need > g_code[at].size - g_code[at].used) {
        const bool alone = need > CODE_BLOCK;
        at = code_block(alone ? (need + DK_MEMBLOCK_ALIGNMENT - 1) & ~(DK_MEMBLOCK_ALIGNMENT - 1)
                              : CODE_BLOCK,
                        alone);
        if (at < 0) {
            return false;
        }
        g_code_cur = alone ? g_code_cur : at;
    }
    CodeBlock *const b = &g_code[at];
    *mb = b->mb;
    *off = b->used;
    b->used += size;
    return true;
}

/* --- diagnostics: shaders a run asked for ------------------------------------------ */

/* logs/shaders-missing.txt: the keys no pack has, a hex key a line. The next
   translation needs just these. */
static FILE *g_missing_file;

static void note_missing(uint64_t key)
{
    static uint32_t n;
    static uint64_t set[16384];
    if (!key_add(set, sizeof(set) / sizeof(set[0]), &n, key)) {
        return;
    }
    FILE *f = log_lazy(&g_missing_file, "shaders-missing.txt");
    if (f) {
        fprintf(f, "%016lx\n", LU(key));
        if (n % 32 == 1) {
            fflush(f);
        }
    }
}

/* --- shader prefetch -------------------------------------------------------------
 *
 * The service thread loads a shader when it is first drawn with, and in a
 * burst of loads it mostly waits for the SD card. But the game registers its
 * shaders (NC_SHADER_SEEN) some time before (the frame pacing summary tells
 * how long), so a thread reads their pack entries ahead then. It reads only
 * shaders that an earlier run loaded: many are registered and never drawn
 * with. WARM_NAME in the game's folder lists those, and each run adds its
 * new ones.
 *
 * What was read waits for its load, up to g_pf_bytes in g_pf_ents entries;
 * the oldest makes room. shader_prefetch_mib is for games that register
 * shaders long before their first draw.
 *
 * The thread has a better priority than the game's job threads. It hardly
 * runs, as it waits for the SD card; with their priority it would hardly run
 * at all while a scene loads, and the service thread would read. */
#define PF_ENTS_MAX 4096u
static uint32_t g_pf_ents = 512u; /* PF_ENTS_MAX with shader_prefetch_mib */
static uint32_t g_pf_bytes = MIB(8);
/* The list of the shaders to read ahead, and its most keys. */
#define WARM_NAME O2N_WARM_NAME
#define WARM_MAX 32768u
/* The thread: any of the game's three cores. */
#define PF_PRIO 0x24
#define PF_CORES 0x7
#define PF_STACK 0x4000
/* A load does not wait longer than this for the thread to read its entry. */
#define PF_WAIT_MAX_NS 100000000ull
/* With shader_prefetch_mib, a read has to leave this much of the runtime's
   heap (O2N_LAUNCHER_HEAP) free. */
#define PF_HEAP_SPARE (12ull << 20)

/* FREE -> QUEUED (service thread) -> READING (prefetch thread, the entry is
   its own until it is done) -> READY, or FREE if that failed. */
enum { PF_FREE, PF_QUEUED, PF_READING, PF_READY };
typedef struct {
    uint64_t key;   /* in the pack */
    uint64_t seq;   /* its age: of the request, then of the end of the read */
    uint64_t asked; /* tick of the request */
    uint8_t *buf;   /* what was read: size bytes, from malloc */
    uint32_t size, state;
} PfEnt;

static struct {
    Thread t;
    bool up, failed; /* it runs; it could not be started */
    FILE *f[O2N_PACK_PARTS + 1]; /* the thread's own, as g_packs */
    /* All below under the lock. */
    Mutex lock;
    CondVar work, done; /* a request came; a read ended */
    PfEnt e[PF_ENTS_MAX];
    uint64_t seq;       /* the last age given */
    uint32_t bytes;     /* of all that is READY */
    /* Counted since the start. */
    uint64_t asked, dropped, evicted;           /* requests, without a place, read in vain */
    uint64_t found, waited, wait_ticks, own;    /* loads: from here, after a wait, read there */
    uint64_t reads, queue_ticks, read_ticks;    /* the thread's */
    uint64_t failed_reads, heap_skips;          /* and those of them without a result */
} g_pf;

/* The list as it was at the start, sorted, and its length; how many keys this
   run added, which are only in the file. */
static uint32_t g_warm_n, g_warm_added;
static uint64_t *g_warm;

static int u64_cmp(const void *a, const void *b)
{
    const uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

/* Sorts list and leaves each key once; returns how many. */
static uint32_t keys_sort_unique(uint64_t *list, uint32_t n)
{
    qsort(list, n, sizeof(*list), u64_cmp);
    uint32_t kept = n != 0;
    for (uint32_t i = 1; i < n; i++) {
        if (list[i] != list[kept - 1]) {
            list[kept++] = list[i];
        }
    }
    return kept;
}

/* The keys in f, a hex number a line, at most max. 0: a line without one. */
static uint32_t keys_from_file(FILE *f, uint64_t *list, uint32_t max)
{
    uint32_t n = 0;
    for (char line[64]; n < max && fgets(line, sizeof(line), f);) {
        const uint64_t key = strtoull(line, NULL, 16);
        if (key) {
            list[n++] = key;
        }
    }
    return n;
}

static void warm_read(void)
{
    char path[O2N_PATH_MAX];
    if (!game_path(path, WARM_NAME)) {
        return;
    }
    FILE *f = fopen(path, "r");
    if (!f) {
        O2N_INFO("NVN: %s does not exist yet, so nothing is read ahead in this run; the shaders it "
                 "loads go into that file",
                 WARM_NAME);
        return;
    }
    uint64_t *const list = malloc(WARM_MAX * sizeof(*list));
    const uint32_t n = list ? keys_from_file(f, list, WARM_MAX) : 0;
    fclose(f);
    if (!list) {
        return;
    }
    g_warm = list;
    g_warm_n = keys_sort_unique(list, n);
    O2N_INFO("NVN: %s names %u shaders from runs before; as soon as the game registers one of them "
             "it is read in advance",
             WARM_NAME, g_warm_n);
}

static bool warm_has(uint64_t key)
{
    return key_search(g_warm, g_warm_n, sizeof(*g_warm), key) != NULL;
}

/* This run loaded key: the file gets it if it is new. */
static void warm_add(uint64_t key)
{
    static FILE *f;
    if (g_warm_n + g_warm_added >= WARM_MAX || warm_has(key)) {
        return;
    }
    if (!f) {
        char path[O2N_PATH_MAX];
        f = game_path(path, WARM_NAME) ? fopen(path, "a") : NULL;
        if (!f) {
            g_warm_added = WARM_MAX; /* one try */
            return;
        }
    }
    fprintf(f, "%016lx\n", LU(key));
    if (++g_warm_added % 16 == 1) {
        fflush(f);
    }
}

/* When the game first registered each key, and the first loads by the time
   since: under 50 ms, 1 s, 10 s, longer, and never registered. */
#define SEEN_SET 16384u
static uint64_t g_seen_key[SEEN_SET], g_seen_tick[SEEN_SET];
static uint64_t g_gap[5];

static void seen_note(uint64_t key)
{
    static uint32_t n;
    if (key_add(g_seen_key, SEEN_SET, &n, key)) {
        g_seen_tick[key_place(g_seen_key, SEEN_SET, key)] = armGetSystemTick();
    }
}

/* For the first load of key: the ms since it was registered, -1 if it never
   was. */
static int64_t seen_gap(uint64_t key)
{
    const uint32_t i = key_place(g_seen_key, SEEN_SET, key);
    if (!g_seen_key[i]) {
        g_gap[4]++;
        return -1;
    }
    const uint64_t ms = armTicksToNs(armGetSystemTick() - g_seen_tick[i]) / 1000000ull;
    g_gap[(ms >= 50) + (ms >= 1000) + (ms >= 10000)]++;
    return (int64_t)ms;
}

/* The entry of key, whatever its state; NULL: none. */
static PfEnt *pf_find(uint64_t key)
{
    for (PfEnt *e = g_pf.e; e < g_pf.e + g_pf_ents; e++) {
        if (e->key == key && e->state != PF_FREE) {
            return e;
        }
    }
    return NULL;
}

/* The oldest entry in this state but `not`. */
static PfEnt *pf_oldest(uint32_t state, const PfEnt *not)
{
    PfEnt *old = NULL;
    for (PfEnt *e = g_pf.e; e < g_pf.e + g_pf_ents; e++) {
        if (e->state == state && e != not && (!old || e->seq < old->seq)) {
            old = e;
        }
    }
    return old;
}

/* Frees a READY entry. */
static void pf_drop(PfEnt *e)
{
    free(e->buf);
    e->buf = NULL;
    e->state = PF_FREE;
    g_pf.bytes -= e->size;
}

/* Makes room: drops the oldest READY entry but `not`, read in vain. NULL:
   there is none. */
static PfEnt *pf_evict(const PfEnt *not)
{
    PfEnt *const old = pf_oldest(PF_READY, not);
    if (old) {
        pf_drop(old);
        g_pf.evicted++;
    }
    return old;
}

static bool pf_heap_room(uint32_t size)
{
    return g_pf_ents != PF_ENTS_MAX ||
           mallinfo().uordblks + (uint64_t)size + PF_HEAP_SPARE <= O2N_LAUNCHER_HEAP;
}

/* The thread's read of a pack entry, without the lock. NULL: failed, or
   *no_room. */
static uint8_t *pf_read(uint64_t key, uint32_t *size, bool *no_room)
{
    PackPart *part;
    const O2nPackIndex *ix = pack_find(key, &part);
    if (!ix) {
        return NULL;
    }
    FILE **f = &g_pf.f[part - g_packs];
    if (!*f && part->path) {
        *f = open_unbuffered(part->path);
    }
    if (!*f) {
        return NULL;
    }
    *size = ix->size;
    *no_room = !pf_heap_room(ix->size);
    uint8_t *buf = *no_room ? NULL : malloc(ix->size);
    if (buf && fseek(*f, (long)ix->off, SEEK_SET) == 0 && fread(buf, 1, ix->size, *f) == ix->size) {
        return buf;
    }
    free(buf);
    return NULL;
}

/* The oldest request, which is the thread's from now on. Waits for one. */
static PfEnt *pf_next(void)
{
    PfEnt *e = pf_oldest(PF_QUEUED, NULL);
    while (!e) {
        condvarWait(&g_pf.work, &g_pf.lock);
        e = pf_oldest(PF_QUEUED, NULL);
    }
    e->state = PF_READING;
    return e;
}

/* The end of the read of e: size bytes in buf for a load to find, or NULL. */
static void pf_ended(PfEnt *e, uint8_t *buf, uint32_t size)
{
    if (buf) {
        *e = (PfEnt){.key = e->key, .seq = ++g_pf.seq, .asked = e->asked, .buf = buf,
                     .size = size, .state = PF_READY};
        g_pf.bytes += size;
        while (g_pf.bytes > g_pf_bytes && pf_evict(e)) {
        }
    } else {
        e->state = PF_FREE;
    }
    condvarWakeAll(&g_pf.done);
}

static void pf_main(void *arg)
{
    (void)arg;
    mutexLock(&g_pf.lock);
    for (;;) {
        PfEnt *const e = pf_next();
        const uint64_t key = e->key, begun = armGetSystemTick();
        g_pf.queue_ticks += begun - e->asked;

        mutexUnlock(&g_pf.lock); /* the read takes long */
        uint32_t size = 0;
        bool no_room = false;
        uint8_t *const buf = pf_read(key, &size, &no_room);
        mutexLock(&g_pf.lock);

        g_pf.reads++;
        g_pf.read_ticks += armGetSystemTick() - begun;
        g_pf.heap_skips += !buf && no_room;
        g_pf.failed_reads += !buf && !no_room;
        pf_ended(e, buf, size);
    }
}

/* Starts the thread at the first request. One try. */
static bool pf_start(void)
{
    if (g_pf.up || g_pf.failed) {
        return g_pf.up;
    }
    condvarInit(&g_pf.done);
    condvarInit(&g_pf.work);
    mutexInit(&g_pf.lock);
    Thread *const t = &g_pf.t;
    Result rc = threadCreate(t, pf_main, NULL, NULL, PF_STACK, PF_PRIO, -2);
    const bool made = R_SUCCEEDED(rc);
    if (made) {
        svcSetThreadCoreMask(t->handle, -3, PF_CORES);
        rc = threadStart(t);
    }
    if (made && R_FAILED(rc)) {
        threadClose(t);
    }
    g_pf.up = R_SUCCEEDED(rc);
    g_pf.failed = !g_pf.up;
    if (g_pf.failed) {
        O2N_ERR("NVN: no thread to read shaders ahead (0x%x): each one is read at its first draw",
                rc);
        return false;
    }
    o2n_gate_note_own_thread("shader prefetch", t->handle);
    O2N_INFO("NVN: a thread reads shaders ahead (priority 0x%x, cores 0x%x), holding up to %u MiB "
             "of them",
             PF_PRIO, PF_CORES, g_pf_bytes >> 20);
    return true;
}

static NvnShader *sh_kept(uint64_t key);

/* A place for a request: a free one, or that of the oldest READY entry. NULL:
   all are still to be read. */
static PfEnt *pf_place(void)
{
    for (PfEnt *e = g_pf.e; e < g_pf.e + g_pf_ents; e++) {
        if (e->state == PF_FREE) {
            return e;
        }
    }
    return pf_evict(NULL);
}

/* NC_SHADER_SEEN: the game registered key. Service thread. */
static void pf_request(uint64_t key)
{
    seen_note(key);
    pack_open();
    PackPart *part;
    const uint64_t src = swap_key(key); /* what its load will read */
    if (g_pf.failed || !warm_has(key) || sh_kept(key) || !pack_find(src, &part) || !pf_start()) {
        return;
    }
    mutexLock(&g_pf.lock);
    if (!pf_find(src)) {
        PfEnt *const e = pf_place();
        if (e) {
            *e = (PfEnt){.key = src, .seq = ++g_pf.seq, .asked = armGetSystemTick(),
                         .state = PF_QUEUED};
            condvarWakeOne(&g_pf.work);
        }
        g_pf.asked += e != NULL;
        g_pf.dropped += e == NULL;
    }
    mutexUnlock(&g_pf.lock);
}

/* The entry of key once the thread is not reading it, or still reads it
   PF_WAIT_MAX_NS after `since`; NULL: there is none. *waited: it had to wait
   for the thread. */
static PfEnt *pf_settled(uint64_t key, uint64_t since, bool *waited)
{
    PfEnt *e;
    *waited = false;
    while ((e = pf_find(key)) && e->state == PF_READING &&
           armTicksToNs(armGetSystemTick() - since) < PF_WAIT_MAX_NS) {
        *waited = true;
        condvarWaitTimeout(&g_pf.done, &g_pf.lock, 10000000ull);
    }
    return e;
}

/* What a load of size bytes gets of entry e: what was read, the caller's from
   now on, or NULL, and then the load reads it itself. */
static uint8_t *pf_claim(PfEnt *e, uint32_t size)
{
    uint8_t *buf = NULL;
    if (e->state == PF_READY) {
        if (e->size == size) {
            g_pf.found++;
            buf = e->buf;
            e->buf = NULL;
        }
        pf_drop(e);
        return buf;
    }
    g_pf.own++;
    if (e->state == PF_QUEUED) {
        e->state = PF_FREE;
    } /* else what comes of the read goes when it is the oldest */
    return buf;
}

/* For a load: the pack entry of key if the thread has read it (the caller
   frees it), after waiting for a read that has begun. NULL: the caller
   reads. */
static uint8_t *pf_take(uint64_t key, uint32_t size)
{
    uint8_t *buf = NULL;
    if (g_pf.up) {
        const uint64_t begun = armGetSystemTick();
        bool waited;
        mutexLock(&g_pf.lock);
        PfEnt *const e = pf_settled(key, begun, &waited);
        if (e) {
            buf = pf_claim(e, size);
        }
        if (waited) {
            g_pf.waited++;
            g_pf.wait_ticks += armGetSystemTick() - begun;
        }
        mutexUnlock(&g_pf.lock);
    }
    return buf;
}

/* --- diagnostics: shaders a run used, and their textures ---------------------------- */

/* logs/shaders-loaded.txt, a line for each key loaded: the key, "fix" or the
   number of its pack part, the uptime in ms, and the ms since the game had
   registered it (-1: it had not). Read-ahead can be tried offline with
   that. */
#define LOADED_SET 32768
static FILE *g_loaded_file;

static void note_loaded(uint64_t key, const PackPart *part)
{
    static uint64_t set[LOADED_SET];
    static uint32_t n;
    if (!key_add(set, LOADED_SET, &n, key)) {
        return;
    }
    const long gap = (long)seen_gap(key);
    warm_add(key);
    FILE *f = log_lazy(&g_loaded_file, "shaders-loaded.txt");
    if (!f) {
        return;
    }
    char from[16] = "fix";
    if (!from_fix(part)) {
        snprintf(from, sizeof(from), "%u", (uint32_t)(part - g_packs) - g_fix_open);
    }
    fprintf(f, "%016lx %s %lu %ld\n", LU(key), from,
            LU(armTicksToNs(armGetSystemTick()) / 1000000ull), gap);
    if (n % 64 == 1) {
        fflush(f);
    }
}

/* logs/shader-images.txt, what the offline translator cannot see in the
   game's code, once for each case:

   "<key> <image slot> 0x<NVN format> <1: a buffer texture, 0: not>": the
   format an image binding got. The translator declares an unknown one RGBA8
   (as its library does), and the compiler then turns the raw texel an image
   load gives into numbers by that (mesa's GM107 lowering): any other format
   reads wrong. Stores are right, the hardware converts them by the
   descriptor's format.

   "<key> t<binding> pitch": a pitch-linear texture was bound. It has one
   layer, and an array sample of a higher one reads past it on a Switch 1,
   where a Switch 2 takes the last layer there is. The shader build clamps
   the layer for such a binding (o2n_shbuild.py). */
#define IMG_NOTES_MAX 4096u
static FILE *g_img_file;
static uint32_t g_img_notes; /* IMG_NOTES_MAX: no more */

static const uint8_t *gpu_cpu_any(uint64_t gpu, uint64_t n);
static uint64_t tic_addr(const uint32_t *w);
static void tic_log(uint32_t qi, uint32_t id, const uint32_t *w, const char *why);

/* That file for one more line, NULL if it takes none. */
static FILE *img_log(void)
{
    FILE *f = NULL;
    if (g_img_notes < IMG_NOTES_MAX) {
        f = log_lazy(&g_img_file, "shader-images.txt");
        g_img_notes = f ? g_img_notes + 1 : IMG_NOTES_MAX;
    }
    /* The first shows at once that the file is there, the last ends it. */
    if (f && (g_img_notes == 1 || g_img_notes == IMG_NOTES_MAX)) {
        fflush(f);
    }
    return f;
}

/* The format the game uses the image behind a handle in, 0 if that is not
   known; *buffer: whether it is a texel buffer. The texture is found as the
   frame capture finds it, in the table of registrations (game threads write
   it). */
static uint32_t image_format(uint64_t handle, uint32_t *buffer)
{
    const NvnRegEntry *reg = nvn_reg_find_image((uint32_t)handle & 0xFFFFFu);
    const NvnTexHost *tex = reg ? nvn_tex_host(reg->slot) : NULL;
    if (!tex || !tex->used) {
        return 0;
    }
    *buffer = tex->buffer;
    return (reg->view.set & NVN_VIEW_FORMAT) ? reg->view.format : tex->format;
}

/* The shader's image binding k got this handle: a line for the file, unless
   the last one for the binding had the same format. */
static void note_image(NvnShader *s, uint32_t k, uint64_t handle)
{
    uint32_t buffer = 0;
    const uint32_t format = image_format(handle, &buffer);
    if (!format || format > UINT16_MAX || format == s->img_fmt[k]) {
        return;
    }
    s->img_fmt[k] = (uint16_t)format;
    FILE *const out = img_log();
    if (out) {
        fprintf(out, "%016lx %u 0x%x %u\n", LU(s->key), s->img[k].slot & 7u, format, buffer);
    }
}

/* The pool of a GPU address, as o2n_nvn_gpu_pool. The notes ask that for all
   textures and buffers of each draw, so the replay thread keeps the answers,
   by page (blocks start on pages), until the index of blocks changes. */
static int note_pool(uint64_t gpu)
{
    static struct {
        uint64_t page; /* + 1; 0: free */
        uint32_t seq;
        int slot;
    } memo[1024];
    const uint32_t seq = __atomic_load_n(&g_nvn_gpu_spans.seq, __ATOMIC_ACQUIRE);
    const uint64_t page = (gpu >> 12) + 1;
    typeof(&memo[0]) m = &memo[(page ^ page >> 10) % 1024u];
    if (m->seq != seq || m->page != page) {
        m->slot = o2n_nvn_gpu_pool(gpu);
        m->seq = seq;
        m->page = page;
    }
    return m->slot;
}

/* The 8 words of descriptor id in the bound texture pool. NULL: past its end,
   or the CPU cannot read it. Where the pool is, is kept as in note_pool. */
static const uint32_t *tic_words(const NvnReplayState *rs, uint32_t id)
{
    static uint64_t at, count;
    static uint32_t seq;
    static const uint8_t *cpu;
    const uint64_t pool = rs->bound.tex_pool[0], n = rs->bound.tex_pool[1];
    if (!pool || id >= n) {
        return NULL;
    }
    const uint32_t now = __atomic_load_n(&g_nvn_gpu_spans.seq, __ATOMIC_ACQUIRE);
    if (seq != now || at != pool || count != n) {
        seq = now;
        at = pool;
        count = n;
        cpu = gpu_cpu_any(pool, n * 32);
    }
    /* A pool that does not lie in one piece of memory: only the descriptor. */
    const uint8_t *w = cpu ? cpu + id * 32ull : gpu_cpu_any(pool + id * 32ull, 32);
    return (const uint32_t *)w;
}

/* With diagnostics on, what lies in GPU-uncached pools (NVN_POOL_GPU_UNCACHED,
   mapped past the GPU's L2 cache, so that each access goes to memory): 128
   lines, one for each user and pool. The tag tells users apart (shader and
   binding; a target's size and format; the kind of a buffer), fmt names
   them. */
static void __attribute__((format(printf, 3, 4)))
note_uncached(uint32_t slot, uint64_t tag, const char *fmt, ...)
{
    static uint64_t told[128];
    static uint32_t n;
    static uint64_t recent[64]; /* by tag: nearly all calls end here */
    if (n == 128 || !slot || slot > nvn_pools_top()) {
        return;
    }
    const NvnPoolHost *h = &g_nvn.pools[slot - 1];
    if (!(h->flags & NVN_POOL_GPU_UNCACHED)) {
        return;
    }
    tag ^= (uint64_t)slot << 48;
    uint64_t *r = &recent[(tag ^ tag >> 20 ^ tag >> 44) % 64u];
    if (*r == tag) {
        return;
    }
    *r = tag;
    if (key_index(told, n, tag) < n) {
        return;
    }
    told[n++] = tag;
    va_list args;
    char user[96];
    va_start(args, fmt);
    vsnprintf(user, sizeof(user), fmt, args);
    va_end(args);
    O2N_INFO("NVN: %s in a GPU-uncached memory pool: %u (0x%lx bytes, flags 0x%x), which is "
             "mapped %s the GPU's L2 cache",
             user, slot, LU(h->size), h->flags,
             o2n_nvn_pool_gpu_uncached(h->flags) ? "past" : "through (gpu_uncached_pools)");
}

/* The same for a buffer at addr: "vertex", "index" or "uniform", each with a
   kind of its own. */
static void note_uncached_buf(uint64_t addr, uint64_t kind, const char *what)
{
    if (!g_o2n_gfx.diagnostics || !addr) {
        return;
    }
    const int pool = note_pool(addr);
    if (pool > 0) {
        note_uncached((uint32_t)pool, 1ull << 62 | kind, "%s buffers (first at 0x%lx)", what,
                      LU(addr));
    }
}

/* With diagnostics on: the shader's texture binding got handle h. For both
   notes above, a pitch-linear texture and one in a GPU-uncached pool. */
static void note_pitch(const NvnReplayState *rs, NvnShader *s, uint32_t binding, uint32_t h)
{
    const uint32_t bit = 1u << (binding & 31u);
    const uint32_t *w = s->pitch_noted & bit ? NULL : tic_words(rs, h & 0xFFFFFu);
    if (!w) {
        return;
    }
    const uint64_t addr = tic_addr(w);
    const int pool = addr ? note_pool(addr) : 0;
    if (pool > 0) {
        note_uncached((uint32_t)pool, s->key, "a texture of shader %016lx binding %u", LU(s->key),
                      binding);
    }
    const uint32_t kind = (w[2] >> 21) & 7u;
    if (kind == 1 || kind == 2) { /* pitch, with a colour key or without */
        s->pitch_noted |= bit;
        FILE *f = img_log();
        if (f) {
            fprintf(f, "%016lx t%u pitch\n", LU(s->key), binding);
        }
    }
}

static void flush_missing(void)
{
    FILE *const files[] = {g_missing_file, g_loaded_file, g_img_file};
    for (uint32_t i = 0; i < 3; i++) {
        if (files[i]) {
            fflush(files[i]);
        }
    }
}

/* --- loading shaders ---------------------------------------------------------------- */

/* For the frame pacing report: service thread ticks in loads, those of them
   in pack reads, the loads, those of a kept shader; and the ticks in making
   GPU memory blocks. */
static uint64_t g_ld_ticks, g_ld_read_ticks, g_ld_n, g_ld_reused, g_blk_ticks;

static uint32_t g_shaders_loaded;
static uint32_t g_shaders_fix;     /* of them from the fix pack */
static uint32_t g_shaders_missing; /* in no pack */
static uint32_t g_shaders_scratch; /* refused for their scratch */

/* What the graphics shaders loaded so far need at most: does a run ever use
   the scratch the first queue has for the pack's largest? */
static uint32_t g_gfx_scratch_max;
#define GFX_SCRATCH_NOTE 0x4000u /* a new most is logged from here on */

/* Loaded shaders stay for the run, by key: games free programs and make them
   again, and a load reads the SD card and takes code memory, which is never
   given back. All in the record comes from the key and the pack, so the
   programs with a key share it. Once the table is full, a new one belongs
   to its program. Service thread. */
static uint32_t g_sh_table_n;
#define SH_TABLE 16384u
static NvnShader *g_sh_table[SH_TABLE];

/* The place of key's shader, or the free one for it. */
static NvnShader **sh_place(uint64_t key)
{
    uint32_t i = key_home(key, SH_TABLE);
    while (g_sh_table[i] && g_sh_table[i]->key != key) {
        i = (i + 1) & (SH_TABLE - 1);
    }
    return &g_sh_table[i];
}

static NvnShader *sh_kept(uint64_t key)
{
    return *sh_place(key);
}

static void sh_keep(NvnShader *s)
{
    if (g_sh_table_n < SH_TABLE / 4 * 3) {
        g_sh_table_n++;
        s->kept = 1;
        *sh_place(s->key) = s;
    } else {
        ONCE("NVN: %u loaded shaders fill their table; each further one is read again whenever "
             "a program loads it",
             g_sh_table_n);
    }
}

/* A program lets go of its shaders. Those in the table of loaded shaders stay
   there; the others were its alone. */
static void prog_unload(NvnProgHost *p)
{
    for (uint32_t i = 0; i < NVN_STAGES; i++) {
        NvnShader *const s = p->sh[i];
        if (s && !s->kept) {
            free(s);
        }
        p->sh[i] = NULL;
    }
    p->state = 0;
}

/* A device reset takes the code memory away: all shaders go, and programs
   load theirs again. */
static void sh_table_reset(void)
{
    for (uint32_t b = 0; b < NVN_PROG_BLOCKS; b++) {
        NvnProgHost *const block = __atomic_load_n(&g_nvn.prog[b], __ATOMIC_ACQUIRE);
        for (uint32_t i = 0; block && i < NVN_PROG_BLOCK; i++) {
            prog_unload(&block[i]);
        }
    }
    /* After the programs: they still ask a shader whether it is in here. */
    for (uint32_t i = 0; i < SH_TABLE; i++) {
        free(g_sh_table[i]);
    }
    memset(g_sh_table, 0, sizeof(g_sh_table));
    g_sh_table_n = 0;
    g_prog_gen++;
}

static inline bool nibble_set(const uint8_t *map, uint32_t i)
{
    return map[i / 2] & (i % 2 ? 0xF0 : 0x0F);
}

/* A bit for each of the 32 generic attributes that has a value in the map at
   p, of a byte for each or of 4 bits. */
static uint32_t attr_map(const uint8_t *p, bool bytes)
{
    uint32_t set = 0;
    for (uint32_t i = 0; i < 32; i++) {
        const bool there = bytes ? p[i] != 0 : nibble_set(p, i);
        set |= there ? 1u << i : 0;
    }
    return set;
}

/* Which generic attributes the module reads and writes, from the hardware's
   program header, which uam puts at the entry point of graphics shaders:
   +0x18 the inputs (a byte for each in pixel shaders, else 4 bits), +0x36
   the outputs (4 bits). */
static void sh_attrs(NvnShader *s, const uint8_t *mod, const O2nDkshHeader *dh)
{
    enum { HDR_SIZE = 0x50, HDR_IN = 0x18, HDR_OUT = 0x36 };
    uint32_t entry = UINT32_MAX;
    if (s->dk_stage < DkStage_MaxGraphics && dh->programs_offset + 8ull <= dh->control_size) {
        memcpy(&entry, mod + dh->programs_offset + 4, sizeof(entry));
    }
    if (entry + (uint64_t)HDR_SIZE > dh->code_size) {
        return; /* none, or not all there */
    }
    const uint8_t *const hdr = mod + dh->control_size + entry;
    const bool pixel = s->dk_stage == DkStage_Fragment;
    s->attr_in |= attr_map(hdr + HDR_IN, pixel);
    if (s->dk_stage == DkStage_Geometry && (hdr[3] & 1)) {
        /* A pass-through geometry shader (bit 24, uam's "#pragma
           o2n_gs_passthrough") writes only values of a primitive. The GPU
           hands on all generic attributes it gets, as its skip mask is 0. */
        s->attr_out = UINT32_MAX;
    } else if (!pixel) {
        s->attr_out |= attr_map(hdr + HDR_OUT, false);
    }
}

/* Where the pack has the game's shader key, *src being the key it has there
   (a shader swap). NULL: nowhere, which is noted. */
static const O2nPackIndex *load_find(uint64_t key, uint64_t *src, PackPart **part)
{
    *src = swap_key(key);
    const O2nPackIndex *ix = pack_find(*src, part);
    if (*src != key) {
        if (ix) {
            O2N_INFO("NVN: shader_swap: in place of shader %016lx comes %016lx, out of %s", LU(key),
                     LU(*src), from_fix(*part) ? O2N_PACK_FIX_NAME : O2N_PACK_NAME);
            return ix;
        }
        O2N_ERR("NVN: shader_swap: for shader %016lx the pack has no %016lx to put in its place; "
                "it stays as the game made it",
                LU(key), LU(*src));
        *src = key;
        ix = pack_find(key, part);
    }
    if (!ix) {
        note_missing(key);
        if (++g_shaders_missing <= 16) {
            O2N_ERR("NVN: the shader pack lacks shader %016lx%s", LU(key),
                    g_shaders_missing == 16 ? " (from now on they are only counted)" : "");
        }
    }
    return ix;
}

/* The bytes of a pack entry, read ahead or now. */
static uint8_t *load_read(uint64_t src, const O2nPackIndex *ix, FILE *f)
{
    const uint64_t start = armGetSystemTick();
    uint8_t *buf = pf_take(src, ix->size);
    if (!buf) {
        buf = malloc(ix->size);
        if (buf && (fseek(f, (long)ix->off, SEEK_SET) != 0 ||
                    fread(buf, 1, ix->size, f) != ix->size)) {
            free(buf);
            buf = NULL;
        }
    }
    g_ld_read_ticks += armGetSystemTick() - start;
    return buf;
}

/* The deko3d module in a pack entry of size bytes: behind the entry's lists,
   on 8 bytes. NULL: the entry is not a good one. */
static uint8_t *entry_module(uint8_t *buf, uint32_t size)
{
    const O2nPackEntry *e = (const O2nPackEntry *)buf;
    if (size < sizeof(*e) || e->ncbuf > 16 || e->ntex > NVN_SH_MAX_BIND || e->nimg > 8 ||
        e->nsbuf > 16 || e->nc2tex > NVN_SH_MAX_BIND) {
        return NULL;
    }
    const uint32_t binds = (uint32_t)e->ncbuf + e->ntex + e->nimg + e->nsbuf;
    const size_t lists = binds * sizeof(NvnBind) + e->nc2tex * sizeof(O2nPackC2Tex);
    const size_t at = (sizeof(*e) + lists + 7) & ~(size_t)7;
    if (size < at + sizeof(O2nDkshHeader)) {
        return NULL;
    }
    const O2nDkshHeader *dh = (const O2nDkshHeader *)(buf + at);
    const bool ok = dh->magic == O2N_DKSH_MAGIC && dh->program_count == 1 &&
                    (uint64_t)dh->control_size + dh->code_size <= size - at;
    return ok ? buf + at : NULL;
}

/* Whether a queue has the scratch per warp the shader needs. */
static bool load_scratch_ok(uint64_t key, bool compute, uint32_t scratch)
{
    if (scratch <= g_queue_scratch) {
        return true;
    }
    if (compute && scratch <= BIG_SCRATCH_MAX) {
        O2N_INFO("NVN: compute shader %016lx wants 0x%x bytes of scratch in each warp, more than "
                 "usual: the queue for big scratch runs it",
                 LU(key), scratch);
        return true;
    }
    g_shaders_scratch++;
    if (g_shaders_scratch <= 8) {
        O2N_ERR("NVN: shader %016lx is not loaded: it needs 0x%x bytes of scratch per warp, and "
                "the queues have 0x%x (0x%x for compute shaders)%s",
                LU(key), scratch, g_queue_scratch, BIG_SCRATCH_MAX,
                g_shaders_scratch == 8 ? " (later ones are counted only)" : "");
    }
    return false;
}

/* shader_depth_off: takes the depth output out of the module. */
static void load_depth_off(uint64_t key, uint8_t *mod, const O2nDkshHeader *dh)
{
    static uint32_t done;
    if (key_index(g_depth_off, g_ndepth_off, key) == g_ndepth_off) {
        return;
    }
    if (!o2n_dksh_drop_depth(mod, dh->control_size, mod + dh->control_size, dh->code_size)) {
        O2N_ERR("NVN: shader_depth_off cannot change shader %016lx: what the pack has is not a "
                "pixel shader ending in a depth write of the kind uam makes",
                LU(key));
    } else if (++done <= 8) {
        O2N_INFO("NVN: shader_depth_off: shader %016lx no longer writes depth%s",
                 LU(key), done == 8 ? "; later ones are not logged" : "");
    }
}

/* Takes the entry's lists of bindings over. */
static void load_binds(NvnShader *s, const O2nPackEntry *e)
{
    _Static_assert(sizeof(NvnBind) == 2 && offsetof(NvnBind, slot) == 1, "a pack binding");
    _Static_assert(sizeof(NvnC2Tex) == sizeof(O2nPackC2Tex) &&
                       offsetof(NvnC2Tex, kind) == offsetof(O2nPackC2Tex, kind) &&
                       offsetof(NvnC2Tex, tex) == offsetof(O2nPackC2Tex, tex) &&
                       offsetof(NvnC2Tex, samp) == offsetof(O2nPackC2Tex, samp),
                   "a pack bank 2 texture");
    const uint8_t *b = e->bind;
    memcpy(s->cbuf, b, e->ncbuf * sizeof(NvnBind));
    b += e->ncbuf * sizeof(NvnBind);
    memcpy(s->tex, b, e->ntex * sizeof(NvnBind));
    b += e->ntex * sizeof(NvnBind);
    memcpy(s->img, b, e->nimg * sizeof(NvnBind));
    b += e->nimg * sizeof(NvnBind);
    memcpy(s->sbuf, b, e->nsbuf * sizeof(NvnBind));
    b += e->nsbuf * sizeof(NvnBind);
    memcpy(s->c2tex, b, e->nc2tex * sizeof(NvnC2Tex));
    s->ncbuf = e->ncbuf;
    s->ntex = e->ntex;
    s->nimg = e->nimg;
    s->nsbuf = e->nsbuf;
    s->nc2tex = e->nc2tex;
}

/* The scratch per warp of a module, from its program header (deko3d's
   dksh.h): type, entry point, registers, constbuf1's offset and size, then
   that. */
static uint32_t module_scratch(const uint8_t *mod, const O2nDkshHeader *dh)
{
    uint32_t scratch = 0;
    if (dh->programs_offset + 24ull <= dh->control_size) {
        memcpy(&scratch, mod + dh->programs_offset + 20, sizeof(scratch));
    }
    return scratch;
}

/* deko3d's shader from module mod, whose code goes into code memory. */
static bool load_code(NvnShader *s, uint64_t key, const uint8_t *mod, const O2nDkshHeader *dh)
{
    DkMemBlock mb;
    uint32_t off;
    if (!code_alloc(dh->code_size, &mb, &off)) {
        return false;
    }
    memcpy((uint8_t *)dkMemBlockGetCpuAddr(mb) + off, mod + dh->control_size, dh->code_size);
    const uint32_t errors_before = g_dk_errors;
    DkShaderMaker maker;
    dkShaderMakerDefaults(&maker, mb, off);
    maker.control = mod;
    dkShaderInitialize(&s->shader, &maker);
    if (errors_before == g_dk_errors && dkShaderIsValid(&s->shader)) {
        return true;
    }
    O2N_ERR("NVN: shader %016lx: deko3d refused it", LU(key));
    return false;
}

/* The most scratch a graphics shader needed so far, for the setting of the
   first queue's. */
static void gfx_scratch_note(const NvnShader *s)
{
    if (s->dk_stage == DkStage_Compute || s->scratch <= g_gfx_scratch_max) {
        return;
    }
    g_gfx_scratch_max = s->scratch;
    if (s->scratch >= GFX_SCRATCH_NOTE) {
        O2N_INFO("NVN: no graphics shader so far needs as much scratch as %016lx (stage %u): "
                 "0x%x bytes per warp; the first queue has 0x%x",
                 LU(s->key), s->dk_stage, s->scratch, g_queue_scratch);
    }
}

/* Makes the shader from the bytes of its pack entry. */
static NvnShader *load_make(uint64_t key, uint8_t *buf, uint32_t size)
{
    uint8_t *const mod = entry_module(buf, size);
    if (!mod) {
        O2N_ERR("NVN: shader %016lx: bad pack entry", LU(key));
        return NULL;
    }
    const O2nPackEntry *const e = (const O2nPackEntry *)buf;
    const O2nDkshHeader *const dh = (const O2nDkshHeader *)mod;
    if (e->dk_stage > DkStage_Compute) {
        O2N_ERR("NVN: shader %016lx: stage %u in the pack", LU(key), e->dk_stage);
        return NULL;
    }
    const uint32_t scratch = module_scratch(mod, dh);
    if (!load_scratch_ok(key, e->dk_stage == DkStage_Compute, scratch)) {
        return NULL;
    }
    if (e->dk_stage == DkStage_Fragment) {
        load_depth_off(key, mod, dh);
    }
    NvnShader *const s = calloc(1, sizeof(*s) + e->nc2tex * sizeof(s->c2tex[0]));
    if (!s || !load_code(s, key, mod, dh)) {
        free(s);
        return NULL;
    }
    s->key = key;
    s->scratch = scratch;
    s->dk_stage = e->dk_stage;
    s->gs_pt = e->dk_stage == DkStage_Geometry && (e->flags & O2N_PACK_GS_PASSTHROUGH);
    sh_attrs(s, mod, dh);
    load_binds(s, e);
    sbuf_fix_apply(s);
    gfx_scratch_note(s);
    return s;
}

/* The game's shader key, kept from an earlier load or from the pack. NULL:
   not possible, which is logged. */
static NvnShader *load_shader(uint64_t key)
{
    NvnShader *s = sh_kept(key);
    if (s) {
        g_ld_reused++;
        return s;
    }
    pack_open();
    uint64_t src;
    PackPart *part;
    const O2nPackIndex *ix = load_find(key, &src, &part);
    if (!ix) {
        return NULL;
    }
    uint8_t *buf = load_read(src, ix, part->f);
    if (!buf) {
        O2N_ERR("NVN: shader %016lx: pack read failed", LU(key));
        return NULL;
    }
    s = load_make(key, buf, ix->size);
    free(buf);
    if (!s) {
        return NULL;
    }
    g_shaders_loaded++;
    g_shaders_fix += from_fix(part);
    note_loaded(key, part);
    sh_keep(s);
    if (g_shaders_loaded <= 4 || !(g_shaders_loaded & (g_shaders_loaded - 1))) {
        O2N_INFO("NVN: %u shader(s) loaded from the pack so far (%u of them from %s), %u were "
                 "missing and %u over the scratch limit; at most 0x%x bytes of graphics scratch "
                 "per warp",
                 g_shaders_loaded, g_shaders_fix, O2N_PACK_FIX_NAME, g_shaders_missing,
                 g_shaders_scratch, g_gfx_scratch_max);
    }
    return s;
}

/* --- the shaders' own constants ------------------------------------------------------
 *
 * Constant bank 1 is a part of the game's shader code (its c1 segment), and
 * translated code reads it where it indexes it. The game's code has no GPU
 * block and its pages are given back (shader_seen), so the segment is copied
 * to GPU memory at NC_SHADER_SEEN, before that, and found by the shader's key
 * when a program loads. Copies stay until the device goes: a segment has a
 * few KiB at most, all of them about 1% of the code. */
#define C1_BLOCKS 32u
#define C1_BLOCK (1u << 20)
static uint32_t g_c1_n, g_c1_used; /* blocks, and bytes used in the last */
static DkMemBlock g_c1[C1_BLOCKS];

/* Where the copy of a key's segment is: an open table of C1_MAP entries. */
#define C1_MAP (1u << 15)
typedef struct {
    uint64_t key;
    uint64_t gpu;  /* the copy */
    uint32_t size; /* the segment's */
    uint32_t used; /* 1: there is a key here */
} C1Ent;
static C1Ent *g_c1_map;

static uint32_t g_dither; /* gpu_ordered_dither */

BOOT_OPTION(o2n_nvn_set_dither, uint32_t, g_dither)

/* The entry of key, or the free one for it (used is 0). NULL: the table is
   full, or there is no memory for it. */
static C1Ent *c1_entry(uint64_t key)
{
    if (!g_c1_map && !(g_c1_map = calloc(C1_MAP, sizeof(*g_c1_map)))) {
        return NULL;
    }
    uint32_t i = key_home(key, C1_MAP);
    for (uint32_t n = 0; n < C1_MAP; n++, i = (i + 1) % C1_MAP) {
        C1Ent *e = &g_c1_map[i];
        if (!e->used || e->key == key) {
            return e;
        }
    }
    return NULL;
}

/* Room for size bytes in the blocks: at g_c1_used of the last one. */
static bool c1_room(uint32_t size)
{
    if (g_c1_n && size <= C1_BLOCK - g_c1_used) {
        return true;
    }
    DkMemBlock mb = NULL;
    if (g_c1_n < C1_BLOCKS) {
        DkMemBlockMaker mk;
        dkMemBlockMakerDefaults(&mk, g_nvn.dev, C1_BLOCK);
        mb = memblock_create(&mk);
        if (!mb) {
            ONCE("NVN: no memory block for shader constants");
        }
    } else {
        ONCE("NVN: %u MiB of shader constants are in use, which is all there is for them; "
             "shaders from here on have none of their own",
             C1_BLOCKS * C1_BLOCK >> 20);
    }
    if (mb) {
        g_c1[g_c1_n++] = mb;
        g_c1_used = 0;
    }
    return mb != NULL;
}

/* Copies the n bytes at cpu for the free entry e, which is key's then. */
static bool c1_fill(C1Ent *e, uint64_t key, uint64_t cpu, uint32_t n)
{
    static uint32_t count, zero, flattened;
    static uint64_t bytes;
    const uint32_t size = (n + DK_UNIFORM_BUF_ALIGNMENT - 1) & ~(DK_UNIFORM_BUF_ALIGNMENT - 1);
    if (!cpu || !n || n > 0x10000 || !c1_room(size)) {
        return false;
    }
    const uint8_t *src = (const uint8_t *)(uintptr_t)cpu;
    uint8_t *dst = (uint8_t *)dkMemBlockGetCpuAddr(g_c1[g_c1_n - 1]) + g_c1_used;
    uint8_t any = 0;
    for (uint32_t i = 0; i < n; i++) {
        any |= src[i];
    }
    memcpy(dst, src, n);
    memset(dst + n, 0, size - n);
    if (g_dither == O2N_DITHER_FLAT) {
        uint32_t first = 0;
        const uint32_t tables = o2n_dither_flatten(dst, n, &first);
        if (tables && flattened++ < 4) {
            O2N_INFO("NVN: gpu_ordered_dither flat: %u dither matrix(es) in a shader's constants "
                     "made even, beginning at +0x%x",
                     tables, first);
        }
    }
    *e = (C1Ent){key, dkMemBlockGetGpuAddr(g_c1[g_c1_n - 1]) + g_c1_used, size, 1};
    g_c1_used += size;
    bytes += size;
    zero += !any;
    count++;
    if (!(count & (count - 1))) {
        O2N_INFO("NVN: %u shader constant segment(s) kept (%u all zero), %lu KiB", count, zero,
                 LU(bytes >> 10));
    }
    return true;
}

/* The CPU address of a copy's GPU address; NULL for any other. */
static const void *c1_cpu(uint64_t gpu)
{
    for (uint32_t i = 0; i < g_c1_n; i++) {
        const uint64_t off = gpu - dkMemBlockGetGpuAddr(g_c1[i]);
        if (off < C1_BLOCK) {
            return (const uint8_t *)dkMemBlockGetCpuAddr(g_c1[i]) + off;
        }
    }
    return NULL;
}

/* NC_SHADER_SEEN: the shader key has its code at `code` (ncode bytes), its
   constants from +c1a on. False: they have no copy, so the code has to
   stay. */
static bool c1_keep(uint64_t key, uint64_t code, uint64_t ncode, uint64_t c1a)
{
    if (ncode <= c1a) {
        return true;
    }
    C1Ent *e = g_nvn.dev ? c1_entry(key) : NULL;
    if (!e) {
        ONCE("NVN: no copy of the shader constants was made (%s), so the memory of that code stays "
             "taken",
             g_nvn.dev ? "no room is left in the table" : "no device yet");
        return false;
    }
    return e->used || c1_fill(e, key, code + c1a, (uint32_t)(ncode - c1a));
}

/* At a program load. Without a copy yet (the code was seen before there was
   a device, or has its key from no cache) the code is still there:
   nvnProgramSetShaders found n bytes of constants at cpu. */
static bool c1_upload(NvnShader *s, uint64_t cpu, uint32_t n)
{
    C1Ent *e = c1_entry(s->key);
    if (!e || (!e->used && !c1_fill(e, s->key, cpu, n))) {
        return false;
    }
    s->c1_gpu = e->gpu;
    s->c1_size = e->size;
    /* A few, to compare with what the offline tools see. */
    static uint32_t told;
    const uint32_t *w = told < 6 && e->size >= 32 ? c1_cpu(e->gpu) : NULL;
    if (w) {
        told++;
        O2N_INFO("NVN: shader %016lx has %u bytes of constants, the first words: %08x %08x %08x "
                 "%08x %08x %08x %08x %08x",
                 LU(s->key), e->size, w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7]);
    }
    return true;
}

/* --- programs ------------------------------------------------------------------------ */

/* deko3d's stage for each of NVN's. */
static const uint8_t k_dk_stage[NVN_STAGES] = {
    DkStage_Vertex, DkStage_Fragment, DkStage_Geometry,
    DkStage_TessCtrl, DkStage_TessEval, DkStage_Compute,
};

/* The bit of NVN stage ns in NvnReplayState.prog.dirty; 0 for compute. */
static inline uint8_t gstage_bit(uint32_t ns)
{
    const uint32_t st = ns < NVN_STAGES ? k_dk_stage[ns] : DkStage_Compute;
    return st < DkStage_MaxGraphics ? (uint8_t)(1u << st) : 0;
}

static bool reads_bank(const NvnShader *s, uint32_t bank)
{
    const NvnBind *b = s->cbuf, *end = b + s->ncbuf;
    while (b < end && b->slot != bank) {
        b++;
    }
    return b < end;
}

/* Finds the constant banks a loaded shader of p needs besides the game's. */
static void prog_banks(const NvnProgHost *p, uint32_t i)
{
    static uint32_t missing, drivers;
    NvnShader *s = p->sh[i];
    if (reads_bank(s, O2N_PACK_CBUF_OWN) && !c1_upload(s, p->c1[i], p->c1n[i]) && missing++ < 8) {
        O2N_ERR("NVN: shader %016lx uses constants of its own, but they are nowhere to be found "
                "(%u bytes at 0x%lx)",
                LU(s->key), p->c1n[i], LU(p->c1[i]));
    }
    if (reads_bank(s, 0) && drivers++ < 8) {
        O2N_INFO("NVN: shader %016lx uses constant bank 0, the driver's; it gets the base instance "
                 "and the storage buffer tables there, and zero for anything else",
                 LU(s->key));
    }
}

/* Loads the program's shaders, if that was not tried before. True: all are
   there. state: 0 not tried, 1 loaded, 2 failed. */
static bool prog_load(NvnProgHost *p)
{
    enum { ALL_THERE = 1, NOT_ALL = 2 };
    if (p->state) {
        return p->state == ALL_THERE;
    }
    g_prog_gen++;
    p->state = NOT_ALL; /* for every way out but the last */
    uint32_t keys = 0;
    while (keys < p->n && p->keyed[keys]) {
        keys++;
    }
    if (keys < p->n) {
        return false;
    }
    uint32_t stages = 0;
    for (uint32_t i = 0; i < p->n; i++) {
        const uint64_t start = armGetSystemTick();
        NvnShader *s = load_shader(p->key[i]);
        g_ld_n++;
        g_ld_ticks += armGetSystemTick() - start;
        if (!s) {
            g_nvn.programs_missing++;
            return false;
        }
        p->sh[i] = s;
        stages |= 1u << s->dk_stage; /* the pack knows the stage */
        prog_banks(p, i);
    }
    g_prog_gen++;
    p->state = ALL_THERE;
    p->pg_keep = 0;
    p->dk_mask = stages;
    return true;
}

/* --- state deko3d needs help with ------------------------------------------------------ */

/* A blend factor as deko3d hands it to the 3D engine. */
static uint32_t blend_factor_hw(uint32_t f)
{
    return (f & 31) | (f > 31 ? 0xc000u : 0);
}

/* The 7 words with which this deko3d sets the blend state of target id: the
   method's head, then the state, where the alpha destination factor is the
   colour one's by mistake (FuncAlphaDst = dstColorBlendFactor). */
enum { BLEND_WORDS = 7, BLEND_ALPHA_DST = BLEND_WORDS - 1 };
static void blend_words(uint32_t w[BLEND_WORDS], uint32_t id, const DkBlendState *b)
{
    w[0] = 0x20060000u | ((0x781u + 8 * id) & 0x1fff);
    w[1] = b->colorBlendOp;
    w[2] = blend_factor_hw(b->srcColorBlendFactor);
    w[3] = blend_factor_hw(b->dstColorBlendFactor);
    w[4] = b->alphaBlendOp;
    w[5] = blend_factor_hw(b->srcAlphaBlendFactor);
    w[BLEND_ALPHA_DST] = w[3];
}

/* deko3d wrote b for target id just now, and b has an alpha destination
   factor of its own: puts that in. Without it the alpha that is written is
   wrong: a mask with colour Zero/One and alpha One/Zero adds to the
   destination. The words end at the command position (CmdBuf::m_cmdPos, 112
   bytes into the object). If they are not the ones expected it is another
   deko3d, which is left alone. */
static __attribute__((noinline)) void blend_alpha_fix(DkCmdBuf cb, uint32_t id,
                                                      const DkBlendState *b)
{
    uint32_t want[BLEND_WORDS], *end;
    memcpy(&end, (const uint8_t *)cb + 112, sizeof(end));
    uint32_t *const got = end ? end - BLEND_WORDS : NULL;
    const uint32_t alpha = blend_factor_hw(b->dstAlphaBlendFactor);
    blend_words(want, id, b);
    if (got && !memcmp(got, want, sizeof(want))) {
        got[BLEND_ALPHA_DST] = alpha;
        ONCE_INFO("NVN: deko3d puts the colour factor where a blend state's alpha destination "
                  "factor belongs, which is put right from here on; seen first with target %u, "
                  "colour %u/%u, alpha %u/%u",
                  id, b->srcColorBlendFactor, b->dstColorBlendFactor, b->srcAlphaBlendFactor,
                  b->dstAlphaBlendFactor);
        return;
    }
    want[BLEND_ALPHA_DST] = alpha; /* a deko3d that does it right */
    if (!got || memcmp(got, want, sizeof(want))) {
        ONCE("NVN: deko3d did not write the blend method in the known form, so its alpha "
             "destination factors are used unchanged");
    }
}

/* Binds b as the blend state of target id. */
static inline void bind_blend(DkCmdBuf cb, uint32_t id, const DkBlendState *b)
{
    dkCmdBufBindBlendStates(cb, id, b, 1);
    if (b->dstColorBlendFactor != b->dstAlphaBlendFactor) {
        blend_alpha_fix(cb, id, b);
    }
}

/* Binds the game's polygon state with what NVN sets apart from it: rasterizer
   discard, depth clamp, and NVN2's provoking vertex mode. */
static void rast_bind(DkCmdBuf cb, const NvnReplayState *rs)
{
    DkRasterizerState s = rs->rast.state;
    s.depthClampEnable = rs->rast.depth_clamp;
    s.rasterizerEnable = !rs->rast.discard;
    if (rs->rast.provoking) {
        s.provokingVertex = rs->rast.provoking == 1 ? DkProvokingVertex_First
                                                    : DkProvokingVertex_Last;
    }
    dkCmdBufBindRasterizerState(cb, &s);
}

/* --- diagnostics: work left out by its shaders ------------------------------------------ */

/* gpu_bisect (o2n/bisect.h): each phase leaves out other ones of the listed
   shaders. The phase follows the uptime, whatever the frame rate, and is
   drawn as a number in the picture's top left corner (bisect_record), so
   that each frame of a recording tells its phase. */
static uint64_t g_bisect_keys[O2N_BISECT_MAX];
static uint32_t g_bisect_n, g_bisect_ms, g_bisect_phases, g_bisect_phase;
static uint64_t g_bisect_left_out; /* draws */

void o2n_nvn_set_bisect(const uint64_t *keys, uint32_t n, uint32_t phase_ms)
{
    g_bisect_n = keys_set(g_bisect_keys, O2N_BISECT_MAX, keys, n);
    g_bisect_phases = o2n_bisect_phases(g_bisect_n);
    g_bisect_ms = phase_ms;
}

/* Whether this phase leaves out what uses s. NvnShader.bisect: 0 not looked
   up yet, 1 not listed, else 2 + its index. */
static bool bisect_shader(NvnShader *s)
{
    if (!s->bisect) {
        const uint32_t i = key_index(g_bisect_keys, g_bisect_n, s->key);
        s->bisect = (uint16_t)(i < g_bisect_n ? i + 2 : 1);
    }
    return s->bisect >= 2 && o2n_bisect_skips(g_bisect_phase, s->bisect - 2u);
}

/* gpu_skip (o2n/gfx.h): draws and dispatches with a listed shader are left
   out; the first few are logged with what they would have read. */
static uint64_t g_skip_keys[O2N_SKIP_MAX];
static uint32_t g_skip_n, g_skip_logged;
static uint64_t g_skip_left_out, g_skip_draws_left_out; /* dispatches; draws */
static bool g_skip_last; /* that is why draw_ready said no */

void o2n_nvn_set_skip(const uint64_t *keys, uint32_t n)
{
    g_skip_n = keys_set(g_skip_keys, O2N_SKIP_MAX, keys, n);
}

/* NvnShader.skip: 0 not looked up yet, 1 not listed, 2 listed. */
static bool skip_shader(NvnShader *s)
{
    if (!s->skip) {
        s->skip = key_index(g_skip_keys, g_skip_n, s->key) < g_skip_n ? 2 : 1;
    }
    return s->skip == 2;
}

/* Whether left_out holds for a shader of the graphics programs, which
   draw_ready has found (prog.shader). */
static inline bool any_stage(const NvnReplayState *rs, bool (*left_out)(NvnShader *))
{
    for (uint32_t st = 0; st < DkStage_MaxGraphics; st++) {
        if (rs->prog.shader[st] && left_out(rs->prog.shader[st])) {
            return true;
        }
    }
    return false;
}

static bool skip_leaves_out(const NvnReplayState *rs)
{
    return any_stage(rs, skip_shader);
}

static bool bisect_leaves_out(const NvnReplayState *rs)
{
    return any_stage(rs, bisect_shader);
}

/* At each present: the phase now. */
static void bisect_tick(uint64_t presents)
{
    if (!g_bisect_n) {
        return;
    }
    const uint64_t ms = armTicksToNs(armGetSystemTick()) / 1000000ull;
    const uint32_t phase = (uint32_t)(ms / g_bisect_ms % g_bisect_phases);
    if (presents > 1 && phase == g_bisect_phase) {
        return;
    }
    g_bisect_phase = phase;
    uint32_t out = 0;
    for (uint32_t i = 0; i < g_bisect_n; i++) {
        out += o2n_bisect_skips(phase, i);
    }
    O2N_INFO("NVN: bisect step %u of %u since present %lu: skipping %u of the %u shaders on the "
             "list (%lu draws skipped by now)",
             phase, g_bisect_phases, LU(presents), out, g_bisect_n, LU(g_bisect_left_out));
}

/* --- device and memory blocks ------------------------------------------------------ */

static DkMemBlock g_support, g_dummy_mem;

/* --- the driver's constant banks ------------------------------------------------
 *
 * Shaders also read constants that NVN's driver fills in, and GLSLC fixes
 * where they are. Translated shaders find them at the same offsets:
 *
 *  Bank 0: a table for each stage of its 16 storage buffers, {address (64
 *    bits), size (32 bits), 0}. Translated global memory accesses look their
 *    address up in it; with no match a load reads 0 and a store is dropped.
 *    The vertex stage also has the draw's base instance (GLSLC adds it to
 *    the instance ID), and compute the dispatch's workgroup counts x, y, z
 *    at 4, 8 and 12, below the per-shader part from 0x10 on (a shader
 *    compares c0[4] and c0[8] with its workgroup ID to know the last group
 *    of a row or column). All else reads 0.
 *  Bank 2: the tables of texture handles (nvn_pack.h O2N_PACK_C2_*), for
 *    shaders that pair separate textures and samplers or index a table. Made
 *    from the handles the replay keeps (NvnReplayState.bound: tex, img,
 *    sep_tex, sep_samp).
 *  Bank 24: NVN2's push constants (RecPush).
 *
 * The graphics stages have all of it in one block a queue (its draws run in
 * order): bank 0 for each stage, bank 2 for each stage, the push constants.
 * dkCmdBufPushConstants changes it in step with the draws. Those updates
 * belong to the 3D engine and are not in step with compute jobs, so compute
 * gets a new slot of a ring, written by the CPU, each time something in a
 * bank changes; all queues share the ring. */
#define C0_SSBO_SLOTS 16u
#define C0_CS_GROUPS 0x4u
#define C0_BASE_INSTANCE 0x644u
#define C0_GFX_SIZE 0x700u
#define C0_CS_SIZE 0x500u /* its table ends at 0x410; sizes are multiples of 0x100 */
#define C2_SIZE 0xA00u    /* O2N_PACK_C2_END, the same */
#define C2_GFX_BASE (DkStage_MaxGraphics * C0_GFX_SIZE)
#define PUSH_GFX_BASE (C2_GFX_BASE + DkStage_MaxGraphics * C2_SIZE)
#define C0_GFX_BLOCK (PUSH_GFX_BASE + O2N_PUSH_GROUP)

/* Where bank 0 has each deko3d stage's table; 0: no table is known for it. */
static const uint16_t k_c0_ssbo[DkStage_MaxGraphics + 1] = {
    [DkStage_Compute] = 0x310,
    [DkStage_Vertex] = 0x110,
    [DkStage_Geometry] = 0x410,
    [DkStage_Fragment] = 0x510,
};

/* The compute ring. For each bank: its newest slot (0: none it may still
   use) and what the CPU put there. */
#define C0_RING_SIZE (2u << 20)
static DkMemBlock g_c0_ring;
static uint32_t g_c0_ring_off;
static DkGpuAddr g_c0_cs_slot, g_c2_cs_slot, g_push_cs_slot;
static uint32_t g_c0_cs_rows[C0_SSBO_SLOTS][4];
static uint32_t g_c2_cs_words[O2N_PACK_C2_END / 4];
static uint8_t g_push_cs[O2N_PUSH_GROUP];
/* The workgroup counts in the slot, and those the next dispatch wants. All
   ones: indirect, the GPU copies its counts in from the dispatch's buffer. */
static uint32_t g_c0_cs_groups[3], g_c0_want_groups[3];
static uint64_t g_c0_groups_sent, g_c0_groups_copied;

/* The replay writes slots ahead of the GPU, so before the ring comes round
   to a part (a quarter of it), the lists that read slots there must be over.
   For each part and queue, bit 0: the queue's open list reads it; bit 1:
   g_cs_fence is behind the last list that did (ring_submit). g_cs_owner is
   the queue whose list reads what is bound now; for a dispatch on a
   big-scratch queue the game queue it came from, which waits for it. */
#define C0_RING_PARTS 4u
#define C0_PART_SIZE (C0_RING_SIZE / C0_RING_PARTS)
static uint8_t g_cs_state[C0_RING_PARTS][NVN_MAX_QUEUES];
static DkFence g_cs_fence[C0_RING_PARTS][NVN_MAX_QUEUES];
static uint32_t g_cs_part; /* the part written last */
static uint32_t g_cs_owner;
static uint64_t g_cs_waits;
/* The slots above are bound on one queue only, the last that bound compute
   bindings (~0u: none), and only in that round of the ring. Any other
   dispatch must bind again (cs_bound_by). */
static uint32_t g_cs_round, g_cs_last_round, g_cs_last_q = ~0u;

/* Waits until no list reads part p of the ring. */
static void cs_part_wait(uint32_t p)
{
    for (uint32_t qi = 0; qi < NVN_MAX_QUEUES; qi++) {
        const uint8_t state = g_cs_state[p][qi];
        if (!state) {
            continue;
        }
        g_cs_state[p][qi] = 0;
        if (state & 1) {
            ONCE("NVN: the constants of a single command list filled the compute ring and "
                 "overwrote the list's first ones, which the GPU may not have read");
        }
        const DkQueue dq = g_nvn.queues[qi].q;
        if (!(state & 2) || !dq || dkQueueIsInErrorState(dq) ||
            dkFenceWait(&g_cs_fence[p][qi], 0) == DkResult_Success) {
            continue;
        }
        const uint64_t n = ++g_cs_waits;
        if (!(n & (n - 1))) {
            O2N_INFO("NVN: compute constant ring full of what the GPU has still to read, time %lu: "
                     "waited for it",
                     (unsigned long)n);
        }
        dkFenceWait(&g_cs_fence[p][qi], -1);
    }
}

/* Marks the size bytes at off of the ring as read by queue qi's open list. */
static inline void cs_mark(uint32_t qi, uint32_t off, uint32_t size)
{
    const uint32_t last = (off + size - 1) / C0_PART_SIZE;
    for (uint32_t p = off / C0_PART_SIZE; p <= last && p < C0_RING_PARTS; p++) {
        g_cs_state[p][qi] |= 1;
    }
}

/* The next size bytes of the ring. When it comes round no bank may go on
   with its slot: so a slot is written again only a full round after its last
   use, and behind cs_part_wait. */
static uint32_t cs_ring_take(uint32_t size)
{
    if (size > C0_RING_SIZE - g_c0_ring_off) {
        g_cs_round++;
        g_c0_ring_off = 0;
        g_c0_cs_slot = g_c2_cs_slot = g_push_cs_slot = 0;
    }
    const uint32_t off = g_c0_ring_off;
    g_c0_ring_off = off + size;
    /* Only parts it has not been writing already can still be read. */
    const uint32_t last = (off + size - 1) / C0_PART_SIZE;
    for (uint32_t part = off / C0_PART_SIZE; part <= last; part++) {
        if (part == g_cs_part) {
            continue;
        }
        cs_part_wait(part);
        g_cs_part = part;
    }
    if (g_cs_owner < NVN_MAX_QUEUES) {
        cs_mark(g_cs_owner, off, size);
    }
    return off;
}

/* A new slot of size bytes: its GPU address, and in *cpu where to write it.
   The GPU may have its old contents in a cache, from a round ago. */
static DkGpuAddr cs_slot_new(DkCmdBuf cb, uint32_t size, uint8_t **cpu)
{
    const uint32_t off = cs_ring_take(size);
    dkCmdBufBarrier(cb, DkBarrier_None, DkInvalidateFlags_Shader);
    *cpu = (uint8_t *)dkMemBlockGetCpuAddr(g_c0_ring) + off;
    return dkMemBlockGetGpuAddr(g_c0_ring) + off;
}

/* Queue qi's open list reads the slot at gpu (0: none), also when an earlier
   list, or another queue's, had it written: otherwise the ring would only
   wait for that one, and could write over the slot under this one. */
static DkGpuAddr cs_use(uint32_t qi, DkGpuAddr gpu, uint32_t size)
{
    if (gpu && g_c0_ring && qi < NVN_MAX_QUEUES) {
        cs_mark(qi, (uint32_t)(gpu - dkMemBlockGetGpuAddr(g_c0_ring)), size);
    }
    return gpu;
}

/* Whether the slots above are what queue qi has bound. */
static bool cs_bound_by(uint32_t qi)
{
    return g_cs_last_round == g_cs_round && g_cs_last_q == qi;
}

/* A dispatch of queue qi goes out with the slots it has bound. */
static void cs_bound_use(uint32_t qi)
{
    cs_use(qi, g_push_cs_slot, O2N_PUSH_GROUP);
    cs_use(qi, g_c2_cs_slot, C2_SIZE);
    cs_use(qi, g_c0_cs_slot, C0_CS_SIZE);
}

/* The word at byte off of bank 2 for NVN stage ns. A row is 8 bytes: the low
   32 bits of a handle, then 0. */
static uint32_t c2_word(const NvnReplayState *rs, uint32_t ns, uint32_t off)
{
    if (ns >= NVN_STAGES || off % 8 || off < O2N_PACK_C2_TEX || off >= O2N_PACK_C2_END) {
        return 0;
    }
    if (off < O2N_PACK_C2_IMG) {
        return (uint32_t)rs->bound.tex[ns][(off - O2N_PACK_C2_TEX) / 8];
    }
    if (off < O2N_PACK_C2_SEPTEX) {
        const uint32_t image = (off - O2N_PACK_C2_IMG) / 8;
        return image < 8 ? (uint32_t)rs->bound.img[ns][image] : 0;
    }
    if (off < O2N_PACK_C2_SEPSAMP) {
        return rs->bound.sep_tex[ns][(off - O2N_PACK_C2_SEPTEX) / 8];
    }
    return rs->bound.sep_samp[ns][(off - O2N_PACK_C2_SEPSAMP) / 8];
}

/* A bind changed the row at byte off for NVN stage ns: c2_lo to c2_hi are
   the bytes the graphics block is behind with (none if equal). */
static void c2_touch(NvnReplayState *rs, uint32_t ns, uint32_t off)
{
    const uint32_t end = off + 8;
    if (ns >= NVN_STAGES || end > O2N_PACK_C2_END) {
        return;
    }
    uint16_t *lo = &rs->bound.c2_lo[ns], *hi = &rs->bound.c2_hi[ns];
    const bool none = *lo >= *hi;
    if (none || off < *lo) {
        *lo = (uint16_t)off;
    }
    if (none || end > *hi) {
        *hi = (uint16_t)end;
    }
}

/* c2_stage, push_stage and c0_stage: a bank for a deko3d stage (ns: the same
   as NVN's), brought up to date first. {0, 0}: there is no memory for it. */

static inline DkBufExtents cs_bank(DkGpuAddr slot, uint32_t size)
{
    return (DkBufExtents){cs_use(g_cs_owner, slot, size), size};
}

static inline DkBufExtents c2_compute(DkCmdBuf cb, const NvnReplayState *rs, uint32_t ns)
{
    bool stale = !g_c2_cs_slot;
    for (uint32_t i = 0; i < O2N_PACK_C2_END / 4; i += 2) {
        const uint32_t word = c2_word(rs, ns, i * 4);
        stale |= word != g_c2_cs_words[i];
        g_c2_cs_words[i] = word;
    }
    if (stale) {
        uint8_t *cpu;
        const DkGpuAddr slot = cs_slot_new(cb, C2_SIZE, &cpu);
        memcpy(cpu, g_c2_cs_words, sizeof(g_c2_cs_words));
        g_c2_cs_slot = slot;
    }
    return cs_bank(g_c2_cs_slot, C2_SIZE);
}

static DkBufExtents c2_stage(DkCmdBuf cb, NvnReplayState *rs, uint32_t st, uint32_t ns)
{
    const DkBufExtents none = {0, 0};
    if (st == DkStage_Compute) {
        return g_c0_ring ? c2_compute(cb, rs, ns) : none;
    }
    if (!rs->own.gpu || st >= DkStage_MaxGraphics || ns >= NVN_STAGES) {
        return none;
    }
    const DkGpuAddr bank = rs->own.gpu + C2_GFX_BASE + st * C2_SIZE;
    const uint32_t lo = rs->bound.c2_lo[ns], hi = rs->bound.c2_hi[ns], n = hi > lo ? hi - lo : 0;
    if (n) {
        static uint32_t w[O2N_PACK_C2_END / 4];
        for (uint32_t i = 0; i < n / 4; i += 2) {
            w[i] = c2_word(rs, ns, lo + i * 4);
            w[i + 1] = 0;
        }
        dkCmdBufPushConstants(cb, bank, C2_SIZE, lo, n, w);
        rs->bound.c2_lo[ns] = rs->bound.c2_hi[ns] = 0;
    }
    return (DkBufExtents){bank, C2_SIZE};
}

static DkBufExtents push_stage(DkCmdBuf cb, const NvnReplayState *rs, uint32_t st)
{
    DkGpuAddr at = 0;
    if (st != DkStage_Compute) {
        at = rs->own.gpu ? rs->own.gpu + PUSH_GFX_BASE : 0;
    } else if (g_c0_ring) {
        if (!g_push_cs_slot || memcmp(g_push_cs, rs->own.push_cs, sizeof(g_push_cs))) {
            uint8_t *cpu;
            const DkGpuAddr slot = cs_slot_new(cb, O2N_PUSH_GROUP, &cpu);
            memcpy(g_push_cs, rs->own.push_cs, sizeof(g_push_cs));
            memcpy(cpu, g_push_cs, sizeof(g_push_cs));
            g_push_cs_slot = slot;
        }
        at = cs_use(g_cs_owner, g_push_cs_slot, O2N_PUSH_GROUP);
    }
    return (DkBufExtents){at, at ? O2N_PUSH_GROUP : 0};
}

/* Brings rows up to date with a stage's storage buffers. True: something
   changed. */
static inline bool c0_rows_update(uint32_t rows[C0_SSBO_SLOTS][4],
                                  uint64_t ssbo[C0_SSBO_SLOTS][2])
{
    uint32_t changed = 0;
    for (uint32_t r = 0; r < C0_SSBO_SLOTS; r++) {
        const uint64_t at = ssbo[r][0], size = ssbo[r][1];
        const uint32_t w[3] = {(uint32_t)at, (uint32_t)(at >> 32),
                               size < UINT32_MAX ? (uint32_t)size : UINT32_MAX};
        for (uint32_t i = 0; i < 3; i++) {
            changed |= rows[r][i] ^ w[i];
            rows[r][i] = w[i];
        }
    }
    return changed;
}

static inline DkBufExtents c0_compute(DkCmdBuf cb, NvnReplayState *rs, uint32_t ns)
{
    const bool rows = c0_rows_update(g_c0_cs_rows, rs->bound.ssbo[ns]);
    if (rows || !g_c0_cs_slot ||
        memcmp(g_c0_cs_groups, g_c0_want_groups, sizeof(g_c0_cs_groups))) {
        uint8_t *cpu;
        const DkGpuAddr slot = cs_slot_new(cb, C0_CS_SIZE, &cpu);
        memcpy(g_c0_cs_groups, g_c0_want_groups, sizeof(g_c0_cs_groups));
        memcpy(cpu + C0_CS_GROUPS, g_c0_cs_groups, sizeof(g_c0_cs_groups));
        memcpy(cpu + k_c0_ssbo[DkStage_Compute], g_c0_cs_rows, sizeof(g_c0_cs_rows));
        g_c0_cs_slot = slot;
    }
    return cs_bank(g_c0_cs_slot, C0_CS_SIZE);
}

static DkBufExtents c0_stage(DkCmdBuf cb, NvnReplayState *rs, uint32_t st, uint32_t ns)
{
    const DkBufExtents none = {0, 0};
    if (st == DkStage_Compute) {
        return g_c0_ring ? c0_compute(cb, rs, ns) : none;
    }
    if (!rs->own.gpu || st >= DkStage_MaxGraphics) {
        return none;
    }
    const DkGpuAddr bank = rs->own.gpu + st * C0_GFX_SIZE;
    const uint32_t table = k_c0_ssbo[st];
    if (table) {
        const bool rows = c0_rows_update(rs->own.rows[st], rs->bound.ssbo[ns]);
        if (rows || !rs->own.rows_count[st]) {
            rs->own.rows_count[st] = 1;
            dkCmdBufPushConstants(cb, bank, C0_GFX_SIZE, table, sizeof(rs->own.rows[st]),
                                  rs->own.rows[st]);
        }
    }
    return (DkBufExtents){bank, C0_GFX_SIZE};
}

/* Before a draw: its base instance, for the vertex stage's bank 0. */
static void c0_base_instance(DkCmdBuf cb, NvnReplayState *rs, uint32_t base_instance)
{
    if (rs->own.base_instance == base_instance || !rs->own.gpu) {
        return;
    }
    rs->own.base_instance = base_instance;
    dkCmdBufPushConstants(cb, rs->own.gpu + DkStage_Vertex * C0_GFX_SIZE, C0_GFX_SIZE,
                          C0_BASE_INSTANCE, sizeof(base_instance), &base_instance);
}

/* Before a dispatch of cs: the workgroup counts its bank 0 has to have.
   groups NULL: indirect, which always takes a new slot, as the GPU writes
   the counts into it (c0_cs_copy_groups). True: the compute bindings must be
   made again, for a slot with these counts. */
static bool c0_cs_groups(const NvnShader *cs, const uint32_t *groups)
{
    if (!cs || !reads_bank(cs, 0)) {
        return false;
    }
    if (groups) {
        memcpy(g_c0_want_groups, groups, sizeof(g_c0_want_groups));
        if (g_c0_cs_slot && !memcmp(groups, g_c0_cs_groups, sizeof(g_c0_cs_groups))) {
            return false;
        }
    } else {
        memset(g_c0_want_groups, 0xFF, sizeof(g_c0_want_groups));
        g_c0_cs_slot = 0;
    }
    if (!g_c0_groups_sent) {
        O2N_INFO("NVN: the driver's constant bank 0 is read by compute shader %016lx: words 4, 8 "
                 "and 12 get the workgroup counts of its dispatch (first %s)",
                 LU(cs->key), groups ? "direct" : "indirect");
    }
    g_c0_groups_sent++;
    return true;
}

/* Between the bindings and an indirect dispatch: has the GPU copy the counts
   at counts into the slot just bound, if that waits for them. */
static void c0_cs_copy_groups(DkCmdBuf cb, DkGpuAddr counts)
{
    if (g_c0_cs_slot && g_c0_cs_groups[0] == ~0u) {
        g_c0_groups_copied++;
        dkCmdBufCopyBuffer(cb, counts, g_c0_cs_slot + C0_CS_GROUPS, sizeof(g_c0_cs_groups));
        dkCmdBufBarrier(cb, DkBarrier_Full, DkInvalidateFlags_Shader);
    }
}

/* --- the device ----------------------------------------------------------------- */

static uint32_t g_gpu_sms, g_gpu_warps; /* the GPU's SMs and warps an SM; 0: not known */

/* A white texture of one texel and a default sampler, for descriptors the
   game should have but does not. */
NvnDummy g_nvn_dummy;
static DkImage g_dummy_img;

static void make_dummies(void)
{
    DkImageLayout layout;
    DkImageLayoutMaker one;
    dkImageLayoutMakerDefaults(&one, g_nvn.dev);
    one.dimensions[0] = one.dimensions[1] = 1;
    one.format = DkImageFormat_RGBA8_Unorm;
    dkImageLayoutInitialize(&layout, &one);
    const uint32_t size = O2N_ALIGN_UP((uint32_t)dkImageLayoutGetSize(&layout),
                                       (uint32_t)DK_MEMBLOCK_ALIGNMENT);
    DkMemBlockMaker mk;
    dkMemBlockMakerDefaults(&mk, g_nvn.dev, size);
    mk.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
    if (!(g_dummy_mem = memblock_create(&mk))) {
        O2N_ERR("NVN: no memory for the placeholder texture");
        return;
    }
    memset(dkMemBlockGetCpuAddr(g_dummy_mem), 0xFF, size); /* all channels 1 */
    DkImageView view;
    dkImageInitialize(&g_dummy_img, &layout, g_dummy_mem, 0);
    dkImageViewDefaults(&view, &g_dummy_img);
    dkImageDescriptorInitialize(&g_nvn_dummy.texture, &view, false, false);
    DkSampler sampler;
    dkSamplerDefaults(&sampler);
    dkSamplerDescriptorInitialize(&g_nvn_dummy.sampler, &sampler);
    g_nvn_dummy.ok = true;
}

/* The support buffer of the translated shaders, binding 0 in each: a render
   scale of 1 for all its 73 entries, no alpha test, no BGRA targets. The
   viewport fields change with the viewport; these are for the first draws. */
static void make_support(void)
{
    DkMemBlockMaker mk;
    dkMemBlockMakerDefaults(&mk, g_nvn.dev, SUPPORT_SIZE);
    g_support = memblock_create(&mk);
    if (!g_support) {
        return;
    }
    static const float viewport[2][4] = {
        {2.0f / SC_WIDTH, 2.0f / SC_HEIGHT, 1.0f, 0.0f}, /* 0x90: the inverse */
        {SC_WIDTH, SC_HEIGHT, 1.0f, 0.0f},               /* 0xA0: the size */
    };
    float *f = dkMemBlockGetCpuAddr(g_support);
    memset(f, 0, SUPPORT_SIZE);
    memcpy(f + 0x90 / 4, viewport, sizeof(viewport));
    for (uint32_t i = 0; i < 73; i++) {
        f[(0xC0 + 16 * i) / 4] = 1.0f;
    }
}

/* The compute constant ring, zeroed, with nothing in it. */
static void make_cs_ring(void)
{
    /* What the queues still have of an older one is not theirs any more. */
    g_cs_round++;
    g_cs_last_q = ~0u;
    g_cs_part = g_c0_ring_off = 0;
    g_push_cs_slot = g_c2_cs_slot = g_c0_cs_slot = 0;
    memset(g_cs_state, 0, sizeof(g_cs_state));

    DkMemBlockMaker maker;
    dkMemBlockMakerDefaults(&maker, g_nvn.dev, C0_RING_SIZE);
    g_c0_ring = memblock_create(&maker);
    if (!g_c0_ring) {
        O2N_ERR("NVN: no ring for constant bank 0 of compute work; compute shaders that use it get "
                "no values");
        return;
    }
    memset(dkMemBlockGetCpuAddr(g_c0_ring), 0, C0_RING_SIZE);
}

static void stall_queue_make(void);

/* A queue takes its scratch per warp times these numbers of the GPU; deko3d
   reads the same ones when it makes the device. */
static void gpu_size_note(void)
{
    const nvioctl_gpu_characteristics *const gpu = nvGpuGetCharacteristics();
    if (!gpu) {
        return;
    }
    g_gpu_warps = gpu->sm_arch_warp_count;
    g_gpu_sms = gpu->num_gpc * gpu->num_tpc_per_gpc;
    const uint64_t bytes = (uint64_t)g_queue_scratch * g_gpu_sms * g_gpu_warps;
    O2N_INFO("NVN: a queue has 0x%x bytes of scratch per warp, %u KiB in all (GPU with %u SMs x %u "
             "warps)",
             g_queue_scratch, (unsigned)(bytes >> 10), g_gpu_sms, g_gpu_warps);
}

/* The deko3d device and what every queue needs, at the first call. 0, or an
   error result. */
static uint32_t make_device(uint32_t origin, uint32_t depth)
{
    if (g_nvn.device_up) {
        return 0;
    }
    DkDeviceMaker want;
    dkDeviceMakerDefaults(&want); /* origin upper left, depth 0 to 1 */
    const char *origin_text = "upper left", *depth_text = "0..1";
    if (origin == NVN_ORIGIN_LOWER_LEFT) {
        want.flags |= DkDeviceFlags_OriginLowerLeft;
        origin_text = "lower left";
    }
    if (depth == NVN_DEPTH_NEAR_IS_MINUS_W) {
        want.flags |= DkDeviceFlags_DepthMinusOneToOne;
        depth_text = "-1..1";
    }
    want.cbAlloc = dk_alloc;
    want.cbFree = dk_free;
    want.cbDebug = dk_debug;
    const DkDevice dev = g_nvn.dev = dkDeviceCreate(&want);
    if (!dev) {
        O2N_ERR("NVN: deko3d made no device");
        return k_fail;
    }
    static bool checked; /* the device is made again after the self-test */
    if (!checked) {
        dk_clear_check(dev);
        dk_zcull_check(dev);
        checked = true;
    }
    make_support();
    make_cs_ring();
    make_dummies();
    stall_queue_make();
    /* What a later call asks for again. */
    g_nvn.depth = depth;
    g_nvn.origin = origin;
    __atomic_store_n(&g_nvn.device_up, true, __ATOMIC_RELEASE);
    O2N_INFO("NVN: deko3d device up: origin %s, depth %s; %lu KiB of the runtime heap in use",
             origin_text, depth_text, LU(mallinfo().uordblks >> 10));
    pack_open(); /* before any queue: the first one's scratch is the pack's to say */
    gpu_size_note();
    return 0;
}

/* --- options for the game's memory pools ---------------------------------------- */

/* gpu_map_headroom_mib: what a map of lazy memory for the GPU leaves free for
   the game's own heap. Kept small. A map that is refused costs a wrong
   picture (the stand-in block), or a GPU timeout when it was a buffer of
   every frame; the game's heap grows slowly once it has loaded, and the
   reclaim gives zero pages back all the time. */
static uint64_t g_map_headroom = 128ull << 20;
#define GPU_MAP_HEADROOM g_map_headroom
/* After the time of this many waits (O2N_COMMIT_OOM_WAIT_NS each, 100 ms in
   all) a GPU map leaves only GPU_MAP_WAIT_KEEP free, and takes its memory
   piece by piece (gpu_commit). */
#define GPU_MAP_WAIT_KEEP MIB(4)
#define GPU_MAP_WAIT_EARLY 20u

/* game.ini gpu_map_headroom */
void o2n_nvn_set_map_headroom(uint32_t mib)
{
    g_map_headroom = MIB((uint64_t)mib);
}

void o2n_nvn_set_shader_prefetch(uint32_t mib)
{
    if (!mib) {
        return;
    }
    g_pf_ents = PF_ENTS_MAX;
    g_pf_bytes = mib << 20;
}

/* gpu_uncached_pools (o2n/config.h): whether pools the game made GPU-uncached
   are mapped so, past the GPU's L2 cache. */
static uint32_t g_uncached_pools;

bool o2n_nvn_pool_gpu_uncached(uint32_t flags)
{
    return g_uncached_pools == O2N_CACHED_POOLS_UNCACHED && (flags & NVN_POOL_GPU_UNCACHED);
}

BOOT_OPTION(o2n_nvn_set_uncached_pools, uint32_t, g_uncached_pools)

/* The deko3d memory block flags for a pool's memory. */
static uint32_t pool_dk_flags(const NvnPoolHost *h)
{
    const uint32_t gpu = o2n_nvn_pool_gpu_uncached(h->flags) ? DkMemBlockFlags_GpuUncached
                                                             : DkMemBlockFlags_GpuCached;
    if (o2n_nvn_pool_cpu_cached(h->flags)) {
        return gpu | DkMemBlockFlags_CpuCached;
    }
    return h->flags & NVN_POOL_CPU_NO_ACCESS ? gpu : gpu | DkMemBlockFlags_CpuUncached;
}

/* After a block was made over the size bytes at cpu, the game's memory: for
   a CPU-uncached one libnx's nvMapCreate has to make the pages uncached, and
   says nothing when that fails. The game's writes would then stay in the
   CPU's cache where the GPU does not see them. Looks at the first and the
   last page; the first good one is logged, and 8 bad ones. */
static void pool_attr_check(uint32_t slot, const uint8_t *cpu, uint64_t size, uint32_t flags)
{
    static bool looked;
    static uint32_t bad;
    if (!size || (flags & DkMemBlockFlags_CpuAccessMask) != DkMemBlockFlags_CpuUncached) {
        return;
    }
    const uint64_t first = (uint64_t)(uintptr_t)cpu, last = first + size - 0x1000;
    for (uint32_t i = 0; i < 2; i++) {
        const uint64_t page = i ? last : first;
        MemoryInfo mi;
        u32 pi;
        const Result rc = svcQueryMemory(&mi, &pi, page);
        if (R_SUCCEEDED(rc) && (mi.attr & MemAttr_IsUncached)) {
            if (!looked) {
                O2N_INFO("NVN: memory pool %u: the CPU reaches its memory block uncached (state "
                         "0x%x, attributes 0x%x)",
                         slot, mi.type, mi.attr);
            }
        } else {
            o2n_nvn_cached_pool_left();
            if (bad++ < 8) {
                O2N_ERR("NVN: memory pool %u: 0x%lx is still CPU-cached (query 0x%x, state 0x%x, "
                        "permission %u, attributes 0x%x) and the GPU may miss what the game writes "
                        "there; its flushes of such pools run from now on",
                        slot, (unsigned long)page, rc, mi.type, mi.perm, mi.attr);
            }
        }
        looked = true; /* only the very first page looked at */
    }
}

/* --- memory given back from the game's GPU-only pools (o2n/giveback.h) -------
 *
 * A game reserves big pools for render targets and for virtual pools, and
 * parts of them are never used. If the CPU has no access to a pool and the
 * game mapped its memory itself (alias region, below the lazy heap), each
 * chunk of O2N_GB_CHUNK that holds only zeros at the pool's creation is
 * returned to the system. It comes back when it is needed: in gpu_commit,
 * ahead of a GPU block over it, or in pool_block, which fills all gaps when
 * the game finalizes the pool. Service thread. */
#define GB_MIN_POOL (4ull << 20)
#define GB_MAX_ALIAS (64ull << 30)

/* The state (the exception entry reads it too: commit_asm.s), with a bit
   for each chunk of the region in each map. */
O2nGiveback g_o2n_gb;
O2nGbKeep g_o2n_gb_keep;
typedef uint64_t GbMap[(GB_MAX_ALIAS >> O2N_GB_SHIFT) / 64];
static GbMap g_gb_bits, g_gb_drop_bits;                      /* g_o2n_gb: bits, dropped */
static GbMap g_gb_keep_bits, g_gb_reused_bits, g_gb_lost_bits; /* g_o2n_gb_keep's */
static bool g_gb_up, g_gb_tried;

static const O2nGbOps k_gb_ops = {
    .unmap = o2n_commit_svc_unmap, .map = o2n_commit_svc_map, .all_zero = o2n_safe_all_zero};

static uint32_t g_gb_pools, g_gb_take_fail; /* logged: pools that gave, takes that failed */

bool o2n_nvn_own_images(void)
{
    return __atomic_load_n(&g_nvn_tested.ximg, __ATOMIC_ACQUIRE) == 1 ||
           __atomic_load_n(&g_nvn_tested.force_noimage, __ATOMIC_ACQUIRE);
}

/* A chunk's start at or below, and at or above, an address. */
static inline uint64_t gb_floor(uint64_t a)
{
    return a & ~(O2N_GB_CHUNK - 1);
}

static inline uint64_t gb_ceil(uint64_t a)
{
    return gb_floor(a + O2N_GB_CHUNK - 1);
}

static inline bool gb_up(void)
{
    return __atomic_load_n(&g_gb_up, __ATOMIC_ACQUIRE);
}

/* Sets g_o2n_gb up at the first call; true if that went well. */
static bool gb_ready(void)
{
    const bool tried = g_gb_tried;
    g_gb_tried = true; /* no second try */
    if (tried) {
        return g_gb_up;
    }
    u64 base = 0, size = 0;
    if (R_FAILED(svcGetInfo(&base, InfoType_AliasRegionAddress, CUR_PROCESS_HANDLE, 0)) ||
        R_FAILED(svcGetInfo(&size, InfoType_AliasRegionSize, CUR_PROCESS_HANDLE, 0))) {
        return false;
    }
    /* It ends at the lazy heap. The side range below that is the runtime's
       and never a pool's, except for the boot self-test's. */
    uint64_t end = g_o2n_gate.lazy ? g_o2n_gate.lazy_b : base + size;
    end = end < base + GB_MAX_ALIAS ? end : base + GB_MAX_ALIAS;
    if (end <= base || !o2n_gb_init(&g_o2n_gb, base, end - base, g_gb_bits)) {
        O2N_ERR("NVN: no reservation over the alias region (0x%lx, 0x%lx bytes): memory of "
                "GPU-only pools stays with them",
                (unsigned long)base, (unsigned long)size);
        return false;
    }
    /* The bits the two trackers keep, a chunk each. */
    O2nGbKeep *const keep = &g_o2n_gb_keep;
    keep->bits = g_gb_keep_bits;
    keep->lost = g_gb_lost_bits;
    keep->reused = g_gb_reused_bits;
    g_o2n_gb.dropped = g_gb_drop_bits;
    __atomic_store_n(&g_gb_up, true, __ATOMIC_RELEASE);
    return true;
}

bool o2n_nvn_gb_ready(void)
{
    return gb_ready();
}

/* Whether a pool gives memory back when it is made. */
static bool gb_pool(const NvnPoolHost *h)
{
    const uint32_t f = h->flags;
    if (!(f & NVN_POOL_CPU_NO_ACCESS) || (f & (NVN_POOL_VIRTUAL | NVN_POOL_SHADER_CODE)) ||
        !(f & (NVN_POOL_COMPRESSIBLE | NVN_POOL_PHYSICAL))) {
        return false;
    }
    return h->cpu && h->size >= GB_MIN_POOL &&
           !o2n_commit_inside(&g_o2n_commit, (uint64_t)(uintptr_t)h->cpu);
}

/* A new pool (nvnMemoryPoolInitialize: NC_POOL_BLOCK with a[1] = 2) gives
   back its zero chunks, before any GPU block needs them mapped. */
static void gb_give_pool(uint32_t slot)
{
    NvnPoolHost *h = &g_nvn.pools[slot - 1];
    if (!h->used || h->state || h->part.list || g_nvn_tested.giveback == 2 || !gb_pool(h) ||
        !gb_ready()) {
        return;
    }
    const uint64_t start = armGetSystemTick();
    const uint64_t got = o2n_gb_give(&g_o2n_gb, (uint64_t)(uintptr_t)h->cpu, h->size, &k_gb_ops);
    __atomic_store_n(&h->back.at_start, got, __ATOMIC_RELEASE);
    if (!got || g_gb_pools++ >= 16) {
        return;
    }
    O2N_INFO("NVN: memory pool %u (flags 0x%x) gives back %lu of its %lu MiB, which were never "
             "written, until the GPU uses them (took %lu ms); all such pools: %lu MiB",
             slot, h->flags, LU(got >> 20), LU(h->size >> 20),
             LU(armTicksToNs(armGetSystemTick() - start) / 1000000), LU(g_o2n_gb.out >> 20));
}

/* How much of the chunks under [addr, addr + size) is given back. */
static uint64_t gb_need(uint64_t addr, uint64_t size)
{
    if (!size || !g_gb_up) {
        return 0;
    }
    const uint64_t lo = gb_floor(addr);
    return o2n_gb_out(&g_o2n_gb, lo, gb_ceil(addr + size) - lo);
}

/* Maps what is given back in [addr, addr + size). While the process has no
   room it asks for a reclaim pass and waits, tries times at most: 5 ms, or
   with memory_wait_wake until memory comes back, which is then no try used
   up. Returns the last result. */
static uint32_t gb_back_wait(uint64_t addr, uint64_t size, uint32_t tries)
{
    uint32_t used = 0;
    for (;;) {
        const uint32_t rc = o2n_gb_back(&g_o2n_gb, addr, size, &k_gb_ops);
        if (!rc || !o2n_commit_rc_waits(rc) || used + 1 >= tries) {
            return rc;
        }
        o2n_reclaim_now(gb_need(addr, size) + (32ull << 20), true);
        if (!o2n_commit_oom_wake()) {
            svcSleepThread(O2N_COMMIT_OOM_WAIT_NS);
            used++;
        } else if (o2n_commit_oom_wait(&g_o2n_commit)) {
            used++;
        }
    }
}

/* Whether own-memory reclaims run (o2n/giveback.h own). Then any use of a chunk
   given back maps it again: the exception entry for the CPU's, the SVC gate
   and gate.c own_pointers for pointers in system calls and IPC requests. */
static bool gb_own_on(void)
{
    return gb_up() && __atomic_load_n(&g_o2n_gb.own, __ATOMIC_ACQUIRE);
}

/* --- what finalized pools leave --------------------------------------------------- */

/* Data of finalized pools (fin_keep): the list of it, with its lock. */
static O2nSpin g_keep_lock = O2N_SPIN_INIT;

/* For gb_status, relaxed atomics, all in bytes unless they count.
   g_keep_*: noted, by how many pools, the hashes' time; given back by
   reclaims; under pools made later, and how many of those.
   g_lost_*: a reclaim had given it back, a later pool or texture has it.
   g_drop_*: chunks given back with their data otherwise, under later pools.
   g_fin_kept: given back by live pools and left so when they ended.
   g_code_drop: shader code. */
static uint64_t g_keep_noted, g_keep_hit_bytes, g_lost_hit_bytes, g_drop_hit_bytes;
static uint32_t g_keep_pools, g_keep_hits, g_lost_hits, g_drop_hits;
static uint64_t g_lost_tex_bytes;
static uint32_t g_lost_tex;
static uint64_t g_keep_ns, g_keep_given, g_fin_kept, g_code_drop;

/* Adds n bytes and one to a pair of the counters above; how many it was
   before. */
static uint32_t gb_count(uint64_t *bytes, uint32_t *count, uint64_t n)
{
    __atomic_add_fetch(bytes, n, __ATOMIC_RELAXED);
    return __atomic_fetch_add(count, 1, __ATOMIC_RELAXED);
}

/* For a reclaim (reclaim.c): the lock of the notes, what it gave back of the
   noted data, and whether the chunk at an address is given back. */
void o2n_nvn_kept_given(uint64_t bytes)
{
    __atomic_add_fetch(&g_keep_given, bytes, __ATOMIC_RELAXED);
}

void o2n_nvn_kept_unlock(void)
{
    o2n_spin_unlock(&g_keep_lock);
}

bool o2n_nvn_kept_trylock(void)
{
    return o2n_spin_trylock(&g_keep_lock);
}

bool o2n_nvn_gb_out(uint64_t at)
{
    return gb_up() && o2n_gb_is_out(&g_o2n_gb, at);
}

/* Whether the words of [lo, hi) are all 0; lo is rounded down to a word. */
static bool words_zero(uint64_t lo, uint64_t hi)
{
    const volatile uint64_t *w = (const volatile uint64_t *)(uintptr_t)(lo & ~7ull);
    for (const volatile uint64_t *end = (const volatile uint64_t *)(uintptr_t)(hi & ~7ull);
         w < end; w++) {
        if (*w) {
            return false;
        }
    }
    return true;
}

/* A texture was made with its data at [p, p + size) in a pool the CPU cannot
   access (nvnTextureInitialize; game threads, so atomics and reads of memory
   only). How many bytes of it are in chunks where a reclaim gave a finalized
   pool's data back, and read zero now: still given back, or mapped again and
   not written since. The game may yet write them. A chunk that goes just
   before it is read here comes back as zeros through the exception entry. */
uint64_t o2n_nvn_lost_zero(const uint8_t *p, uint64_t size)
{
    if (!p || !size || !gb_up() || !__atomic_load_n(&g_keep_given, __ATOMIC_RELAXED)) {
        return 0;
    }
    const uint64_t start = (uint64_t)(uintptr_t)p, end = start + size;
    uint64_t zero = 0;
    for (uint64_t c = gb_floor(start); c < end; c += O2N_GB_CHUNK) {
        if (!o2n_gb_is_lost(&g_o2n_gb_keep, &g_o2n_gb, c)) {
            continue;
        }
        const uint64_t lo = c < start ? start : c;
        const uint64_t hi = c + O2N_GB_CHUNK < end ? c + O2N_GB_CHUNK : end;
        if (o2n_gb_is_out(&g_o2n_gb, c) || words_zero(lo, hi)) {
            zero += hi - lo;
        }
    }
    if (zero) {
        gb_count(&g_lost_tex_bytes, &g_lost_tex, zero);
    }
    return zero;
}

/* nvnMemoryPoolFinalize: the game's allocator has the memory back, and may
   give it to the CPU or a service. With own-memory reclaims what the pool
   gave back stays so: it was zero and is zero again when touched, and to
   map it now would take memory just when the game loads its next scene.
   Without them it must be mapped, since nobody would follow a pointer to it
   in an IPC request. What does not fit stays given back: the next GPU block
   or CPU access that needs it maps it (the exception entry), or the game
   maps or unmaps over it itself (o2n_nvn_gb_forget). */
static void gb_take_pool(uint32_t slot)
{
    NvnPoolHost *const h = &g_nvn.pools[slot - 1];
    if (!g_gb_up || !h->cpu || (h->flags & NVN_POOL_VIRTUAL)) {
        return;
    }
    const uint64_t at = (uint64_t)(uintptr_t)h->cpu;
    if (!gb_own_on()) {
        const uint32_t rc = gb_back_wait(at, h->size, 2);
        if (rc && g_gb_take_fail++ < 8) {
            O2N_INFO("NVN: the finalized memory pool %u gave %lu MiB back that do not fit now "
                     "(0x%x): they stay so until something uses them",
                     slot, LU(gb_need(at, h->size) >> 20), rc);
        }
    } else {
        __atomic_add_fetch(&g_fin_kept, gb_need(at, h->size), __ATOMIC_RELAXED);
    }
    __atomic_store_n(&h->back.at_start, 0, __ATOMIC_RELEASE);
}

/* fin_keep: what happens to the data of a finalized pool that only the GPU
   used (textures, render targets). The game may reuse the memory for other
   things, and then the data is worthless, but it can also build the same pool
   once more and expect its old contents. Giving the memory back at once would
   break the second case, and never giving it back costs memory that many
   games do not touch again. The middle way: whole chunks are remembered with
   a hash of their data (o2n/giveback.h O2nGbKeep), and a reclaim in need of
   memory (src/runtime/reclaim.c) takes the ones that are still unused and
   unchanged.

   Not for chunks that lie partly in another live pool, lazy memory, command
   memory, physical pools (their pages show in virtual ones), or aliases,
   which are part of a physical pool that is still there. */
#define FIN_DROP_SHARED 16 /* most live pools that may have a part of a chunk */
#define FIN_DROP_MIN MIB(1) /* smaller pools are not worth the hashes */

/* Whether fin_keep takes such a pool. */
bool o2n_nvn_fin_drop_wanted(uint32_t flags, const void *mem, uint64_t size)
{
    const uint32_t kinds = NVN_POOL_CPU_NO_ACCESS | NVN_POOL_VIRTUAL | NVN_POOL_PHYSICAL |
                           NVN_POOL_SHADER_CODE;
    const uint64_t a = (uint64_t)(uintptr_t)mem;
    return (flags & kinds) == NVN_POOL_CPU_NO_ACCESS && a && size >= FIN_DROP_MIN &&
           gb_own_on() && a - g_o2n_gb.base < g_o2n_gb.size &&
           !o2n_commit_inside(&g_o2n_commit, a);
}

/* The end of the kernel's memory region at `at`, `limit` at most; 0 when the
   kernel has none to tell. *plain: it is memory from MapPhysicalMemory (type
   5), read-write and without attributes. */
static uint64_t region_end(uint64_t at, uint64_t limit, bool *plain)
{
    MemoryInfo mi;
    u32 pi;
    if (R_FAILED(svcQueryMemory(&mi, &pi, at))) {
        return 0;
    }
    const uint64_t end = mi.addr + mi.size;
    *plain = mi.type == 5 && mi.perm == Perm_Rw && !mi.attr;
    return end <= at ? 0 : end < limit ? end : limit;
}

/* Notes [lo, hi) as far as the hash can read it: plain memory. Under
   g_keep_lock. Returns the bytes noted. */
static uint64_t keep_range(uint64_t lo, uint64_t hi)
{
    uint64_t noted = 0;
    while (lo < hi) {
        bool plain;
        const uint64_t end = region_end(lo, hi, &plain);
        if (!end) {
            break;
        }
        if (plain) {
            noted += o2n_gb_keep(&g_o2n_gb_keep, &g_o2n_gb, lo, end - lo, o2n_gb_hash);
        }
        lo = end;
    }
    return noted;
}

/* A run of whole give-back chunks. */
typedef struct {
    uint64_t lo, hi;
} ChunkRun;

/* The chunks in `in` that live pools other than h touch, a run for each pool,
   in no order. Returns how many; more than FIN_DROP_SHARED: they were not all
   put down. */
static uint32_t chunks_shared(const NvnPoolHost *h, ChunkRun in, ChunkRun run[FIN_DROP_SHARED])
{
    uint32_t n = 0;
    const NvnPoolHost *const end = g_nvn.pools + nvn_pools_top();
    for (const NvnPoolHost *o = g_nvn.pools; o < end && n <= FIN_DROP_SHARED; o++) {
        const uint64_t a = (uint64_t)(uintptr_t)o->cpu, z = a + o->size;
        const bool live = o != h && o->used && a && o->size;
        if (!live || a >= in.hi || z <= in.lo) {
            continue;
        }
        if (n < FIN_DROP_SHARED) {
            run[n] = (ChunkRun){gb_floor(a), gb_ceil(z)};
        }
        n++;
    }
    return n;
}

/* The first part of `in` from at on that is in none of the runs. Empty (lo is
   in.hi): there is no more. */
static ChunkRun chunks_free(ChunkRun in, uint64_t at, const ChunkRun *run, uint32_t n)
{
    ChunkRun part = {at, in.hi};
    for (uint32_t i = 0; i < n;) {
        if (run[i].lo <= part.lo && run[i].hi > part.lo) {
            part.lo = run[i].hi;
            i = 0; /* one looked at before may go on from here */
        } else {
            i++;
        }
    }
    part.lo = part.lo < in.hi ? part.lo : in.hi;
    for (uint32_t i = 0; i < n; i++) {
        if (run[i].lo >= part.lo && run[i].lo < part.hi) {
            part.hi = run[i].lo;
        }
    }
    return part;
}

/* For a pool that has no GPU blocks any more and whose textures have been
   turned back to the Switch 2's order (o2n_nvn_nocpu_pool_gone). Service
   thread. */
static void fin_keep(uint32_t slot)
{
    const NvnPoolHost *h = &g_nvn.pools[slot - 1];
    if (h->virt.alias || h->cmdmem || !o2n_nvn_fin_drop_wanted(h->flags, h->cpu, h->size)) {
        return;
    }
    const uint64_t a = (uint64_t)(uintptr_t)h->cpu;
    const ChunkRun pool = {gb_ceil(a), gb_floor(a + h->size)};
    ChunkRun shared[FIN_DROP_SHARED];
    const uint32_t n = pool.lo < pool.hi ? chunks_shared(h, pool, shared) : 0;
    if (pool.lo >= pool.hi || n > FIN_DROP_SHARED) {
        return;
    }
    const uint64_t start = armGetSystemTick();
    uint64_t noted = 0;
    o2n_spin_lock(&g_keep_lock);
    for (ChunkRun p = chunks_free(pool, pool.lo, shared, n); p.lo < pool.hi;
         p = chunks_free(pool, p.hi, shared, n)) {
        noted += keep_range(p.lo, p.hi);
    }
    o2n_spin_unlock(&g_keep_lock);
    __atomic_add_fetch(&g_keep_ns, armTicksToNs(armGetSystemTick() - start), __ATOMIC_RELAXED);
    if (noted) {
        gb_count(&g_keep_noted, &g_keep_pools, noted);
    }
}

/* nvnMemoryPoolInitialize (game threads: atomics only): what the memory of a
   new pool held before.
    - Data a finalized pool left, still there (fin_keep): a game that makes
      pools again and counts on it. The first ones are logged; the chunks
      count as reused, and reclaims take them last.
    - Such data that a reclaim gave back, not mapped again yet: it reads
      zero, and the game may draw it as if it were there. An error, up to
      256 of them.
    - Chunks given back with their data for another reason (o2n_gb_drop:
      shader code already keyed, levels texture_size cut) and not written
      since: zero as well, which is fine if the game fills the new pool. The
      first ones are logged. */
void o2n_nvn_drop_check(uint32_t slot, uint32_t flags, const void *mem, uint64_t size)
{
    if (!mem || !gb_up()) {
        return;
    }
    const uint64_t a = (uint64_t)(uintptr_t)mem;
    uint64_t lost = 0;
    const uint64_t kept = o2n_gb_keep_made_over(&g_o2n_gb_keep, &g_o2n_gb, a, size, &lost);
    if (lost && gb_count(&g_lost_hit_bytes, &g_lost_hits, lost) < 256) {
        O2N_ERR("NVN: memory pool %u (0x%lx bytes, flags 0x%x) reads zero in %lu KiB: a finalized "
                "pool left data there, and a reclaim gave them back",
                slot, LU(size), flags, LU(lost >> 10));
    }
    if (kept && gb_count(&g_keep_hit_bytes, &g_keep_hits, kept) < 16) {
        O2N_INFO("NVN: %lu KiB of memory pool %u still have the data that a finalized pool left",
                 LU(kept >> 10), slot);
    }
    const uint64_t dropped = __atomic_load_n(&g_o2n_gb.drop_bytes, __ATOMIC_RELAXED)
                                 ? o2n_gb_drop_check(&g_o2n_gb, a, size)
                                 : 0;
    if (dropped && gb_count(&g_drop_hit_bytes, &g_drop_hits, dropped) < 16) {
        O2N_INFO("NVN: memory pool %u starts over old data of which %lu KiB were given back, from "
                 "texture levels left out or from shader code; the game has not written there "
                 "since, so it finds zeros",
                 slot, (unsigned long)(dropped >> 10));
    }
}

/* True if a part of the shader code in [addr, addr + size) went back to the
   system (shader_seen) and has not been filled anew: it reads as zeros, so a
   hash of it means nothing. Called on game threads; uses atomics only. */
bool o2n_nvn_code_gone(uint64_t addr, uint64_t size)
{
    const O2nCommit *c = &g_o2n_commit;
    const bool lazy = o2n_commit_inside(c, addr);
    if (!size || (!lazy && !gb_up())) {
        return false;
    }
    const uint64_t chunk = lazy ? 1ull << c->shift : O2N_GB_CHUNK, end = addr + size;
    for (uint64_t a = addr & ~(chunk - 1); a < end; a += chunk) {
        if (lazy ? !o2n_commit_mapped(c, a) : o2n_gb_is_out(&g_o2n_gb, a)) {
            return true;
        }
    }
    return false;
}

/* Whether memory at addr may be given back with data in it, for shader code
   that has its key (nvnProgramSetShaders then keeps the key by CPU address)
   and levels a texture leaves out (nvn.c tex_cut): lazy memory, and the
   game's own with own-memory reclaims. Game threads: atomics only. */
bool o2n_nvn_may_drop(uint64_t addr)
{
    if (o2n_commit_inside(&g_o2n_commit, addr)) {
        return true;
    }
    return gb_own_on() && addr - g_o2n_gb.base < g_o2n_gb.size;
}

/* The game mapped or unmapped [addr, addr + size) itself (gate.c, game
   threads: atomics only): chunks wholly inside are not ours any more. */
void o2n_nvn_gb_forget(uint64_t addr, uint64_t size)
{
    if (!gb_up()) {
        return;
    }
    (void)o2n_gb_forget(&g_o2n_gb, addr, size);
    o2n_gb_keep_forget(&g_o2n_gb_keep, &g_o2n_gb, addr, size);
}

/* The lines about finalized pools in gb_status. */
static void gb_status_finalized(void)
{
    const uint64_t noted = RLX(g_keep_noted), left = RLX(g_fin_kept),
                   code = RLX(g_code_drop);
    if (!(noted | left | code)) {
        return;
    }
    uint32_t used, full;
    used = full = 0;
    o2n_nvn_shader_cache_stats(&used, &full);
    o2n_spin_lock(&g_keep_lock);
    const uint64_t now = g_o2n_gb_keep.bytes, pushed = g_o2n_gb_keep.pushed;
    const uint32_t runs = g_o2n_gb_keep.n;
    o2n_spin_unlock(&g_keep_lock);
    O2N_INFO_LONG("memory: finalized pools: %lu MiB of their data kept now, in %u runs (noted so "
                  "far %lu MiB from %u pools, hashed in %lu ms; given back by reclaims %lu MiB; "
                  "off the full list %lu MiB). Later pools were made over %lu MiB of it (%u "
                  "pools). Given back while the pools lived, and left so: %lu MiB. Game shader "
                  "code given back: %lu MiB (key table %u used, %u not kept). Cut levels or "
                  "shader code given back with their data, then under later pools: %lu KiB (%u "
                  "pools)",
                  LU(now >> 20), runs, LU(noted >> 20), RLX(g_keep_pools),
                  LU(RLX(g_keep_ns) / 1000000), LU(RLX(g_keep_given) >> 20),
                  LU(pushed >> 20), LU(RLX(g_keep_hit_bytes) >> 20), RLX(g_keep_hits),
                  LU(left >> 20), LU(code >> 20), used, full,
                  LU(RLX(g_drop_hit_bytes) >> 10), RLX(g_drop_hits));
    const uint32_t pools = RLX(g_lost_hits), textures = RLX(g_lost_tex);
    if (pools || textures) {
        O2N_INFO("memory: where data reclaims emptied finalized pools, %u new pools were made "
                 "(which find zeros in %lu KiB) and %u textures (which find zeros in %lu KiB)",
                 pools, LU(RLX(g_lost_hit_bytes) >> 10), textures,
                 LU(RLX(g_lost_tex_bytes) >> 10));
    }
}

/* The status lines about memory given back, when something moved since the
   last ones. */
static void gb_status(void)
{
    static uint64_t given_told, taken_told;
    const uint64_t given = RLX(g_o2n_gb.given), taken = RLX(g_o2n_gb.taken);
    if (!g_gb_up || (given == given_told && taken == taken_told)) {
        return;
    }
    given_told = given;
    taken_told = taken;
    char touched[96] = "", by_reclaims[96] = "";
    const uint64_t faults = RLX(g_o2n_gb.faults), own = RLX(g_o2n_gb.reclaimed);
    if (faults) {
        snprintf(touched, sizeof(touched), "; %lu chunks came back as the CPU used them",
                 LU(faults));
    }
    if (RLX(g_o2n_gb.own)) {
        snprintf(by_reclaims, sizeof(by_reclaims), "; own-memory reclaims did %lu MiB of it",
                 LU(own >> 20));
    }
    O2N_INFO("memory: the system holds %lu MiB taken from the game's %s, %lu MiB at the most; "
             "since the start %lu MiB went there and %lu MiB came back%s%s",
             LU(RLX(g_o2n_gb.out) >> 20),
             own ? "GPU-only pools and own memory" : "GPU-only pools",
             LU(RLX(g_o2n_gb.peak) >> 20), LU(given >> 20), LU(taken >> 20), touched,
             by_reclaims);
    gb_status_finalized();
}

/* --- maps of the game's memory for the GPU ------------------------------------------ */

static void gpu_pend_set(uint64_t addr, uint64_t size);
static bool g_gpu_pools_on;       /* zram_pools: o2n_nvn_gpu_spans */
static uint32_t g_gpu_map_waited; /* maps that had to wait for memory */
/* gpu_map_quick (o2n/gpumap.h): the maps it made at once, and those the
   kernel then refused, so that they waited after all. */
static bool g_map_quick;
static uint32_t g_map_quick_n, g_map_quick_back;
/* Maps that take this long are logged, so many of each kind in a run. */
#define GPU_MAP_SLOW_MS 20u
#define GPU_MAP_SLOW_LINES 256u

/* Milliseconds since tick start; *slow: long enough for a line, and *told
   has room for one more. */
static uint64_t map_ms(uint64_t start, uint32_t *told, bool *slow)
{
    const uint64_t ms = armTicksToNs(armGetSystemTick() - start) / 1000000ull;
    *slow = ms >= GPU_MAP_SLOW_MS && *told < GPU_MAP_SLOW_LINES;
    *told += *slow;
    return ms;
}

static uint64_t process_used(void)
{
    u64 used = 0;
    svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    return used;
}

/* What a map needs and what there is. */
typedef struct {
    uint64_t addr, size;
    uint64_t need;        /* bytes in there not mapped yet */
    uint64_t used, total; /* the process's memory */
    uint64_t keep;        /* to be left free */
} GpuMap;

static inline bool map_fits(const GpuMap *m)
{
    return m->used + m->need + m->keep <= m->total;
}

/* Maps chunks of m from *at on, as many as the free memory holds. False: none
   now, though the kernel may allow it after the next wait. */
static bool map_piece(GpuMap *m, uint64_t *at)
{
    const uint64_t chunk = 1ull << g_o2n_commit.shift, end = m->addr + m->size;
    if (*at >= end || m->used + m->keep + chunk > m->total) {
        return false;
    }
    const uint64_t room = (m->total - m->used - m->keep) & ~(chunk - 1);
    uint64_t to = (*at & ~(chunk - 1)) + room;
    if (to > end || to <= *at) {
        to = end;
    }
    uint64_t failed = 0;
    if (o2n_commit_try_range(&g_o2n_commit, *at, to - *at, &failed)) {
        return false;
    }
    *at = to;
    m->used = process_used();
    m->need = o2n_commit_unmapped(&g_o2n_commit, m->addr, m->size);
    return true;
}

/* Makes room for m: a reclaim pass at once (zero pages, then RAM
   compression; o2n/reclaim.h), then waits like a game thread's map, each of
   which has the supervisor start another pass (oom_want). It does not give
   up early, because a refusal lasts: a whole pool's map is never tried
   again, and a buffer without memory keeps the stand-in's address, and
   draws wrong, as long as it lives.

   Later on the headroom is given up, and m is mapped in pieces as passes
   free memory: otherwise the game's loading threads can take each page
   before there is room for all of m and the headroom at one time.

   The two limits are times, not numbers of waits: with memory_wait_wake a
   wait ends with each batch a pass gives back, well before its 5 ms. */
static void map_wait(GpuMap *m, uint32_t slot)
{
    const uint64_t early_ns = GPU_MAP_WAIT_EARLY * O2N_COMMIT_OOM_WAIT_NS;
    const uint64_t limit_ns = O2N_COMMIT_OOM_TRIES * O2N_COMMIT_OOM_WAIT_NS;
    const uint64_t need0 = m->need, free0 = m->total > m->used ? m->total - m->used : 0;
    const uint64_t start = armGetSystemTick();
    o2n_reclaim_now(m->used + m->need + m->keep - m->total + (32ull << 20), true);
    const uint64_t passed = armGetSystemTick();
    m->used = process_used();
    uint64_t at = m->addr;
    uint32_t pieces = 0, waits = 0;
    const uint64_t first = armGetSystemTick();
    while (m->need && !map_fits(m)) {
        const uint64_t ns = armTicksToNs(armGetSystemTick() - first);
        if (ns >= limit_ns) {
            break;
        }
        if (ns >= early_ns) {
            if (m->keep > GPU_MAP_WAIT_KEEP) {
                m->keep = GPU_MAP_WAIT_KEEP;
                continue;
            }
            if (map_piece(m, &at)) {
                pieces++;
                continue;
            }
        }
        (void)o2n_commit_oom_wait(&g_o2n_commit);
        waits++;
        m->used = process_used();
        m->need = o2n_commit_unmapped(&g_o2n_commit, m->addr, m->size);
    }
    const bool room = !m->need || map_fits(m);
    static uint32_t told;
    bool slow;
    const uint64_t ms = map_ms(start, &told, &slow);
    if (slow) {
        /* Read by scripts/runlines.py, to the last word. */
        O2N_INFO("NVN: memory pool %u: it took %lu ms to get %lu KiB of new memory for a GPU map, "
                 "with %lu KiB free: the service thread reclaimed for %lu ms and waited %u times; "
                 "meanwhile %u pieces were mapped; %s",
                 slot, LU(ms), LU(need0 >> 10), LU(free0 >> 10),
                 LU(armTicksToNs(passed - start) / 1000000ull), waits, pieces,
                 room ? "mapped" : "still no room");
    }
    if (!waits || !room) {
        return;
    }
    const uint32_t n = __atomic_add_fetch(&g_gpu_map_waited, 1, __ATOMIC_RELAXED);
    if (n <= 8 || !(n & (n - 1))) {
        O2N_INFO("NVN: memory pool %u: 0x%lx bytes had to wait %lu ms for memory before the GPU "
                 "map; %u such waits so far, here with %u pieces mapped meanwhile and %lu MiB "
                 "kept for the game at the end",
                 slot, LU(m->size), LU(armTicksToNs(armGetSystemTick() - start) / 1000000), n,
                 pieces, LU(m->keep >> 20));
    }
}

/* gpu_commit for memory the game mapped itself, gb bytes of it given back:
   mapped however full the process is, with reclaim passes for about half a
   second. */
static uint32_t gpu_commit_back(uint32_t slot, uint64_t addr, uint64_t size, uint64_t gb)
{
    static uint32_t told;
    const uint64_t start = armGetSystemTick();
    const uint32_t rc = gb_back_wait(addr, size, 100);
    bool slow;
    const uint64_t ms = map_ms(start, &told, &slow);
    if (slow) {
        O2N_INFO("NVN: memory pool %u: %lu KiB given back earlier were mapped for the GPU again in "
                 "%lu ms (0x%x)",
                 slot, LU(gb >> 10), LU(ms), rc);
    }
    if (rc) {
        O2N_ERR("NVN: memory pool %u: 0x%lx bytes given back earlier cannot be mapped again: 0x%x; "
                "draws that need them are skipped",
                slot, LU(size), rc);
    }
    return rc;
}

/* gpu_commit for lazy memory. */
static uint32_t gpu_commit_lazy(NvnPoolHost *h, uint32_t slot, uint64_t addr, uint64_t size,
                                bool quick_ok)
{
    gpu_pend_set(addr, size); /* before a chunk's state is read (o2n_nvn_gpu_held) */
    GpuMap m = {.addr = addr, .size = size, .keep = GPU_MAP_HEADROOM};
    m.need = o2n_commit_unmapped(&g_o2n_commit, addr, size);
    if (!m.need) {
        /* All mapped, but chunks on probation (zram_pools) are hidden from
           the game until it touches them. The block needs them shown, which
           mapping the range does (zin); that takes no memory. */
        const uint32_t rc = g_gpu_pools_on ? o2n_commit_range(&g_o2n_commit, addr, size) : 0;
        if (rc) {
            O2N_ERR("NVN: memory pool %u: 0x%lx bytes of lazy memory cannot be made visible again: "
                    "0x%x",
                    slot, LU(size), rc);
        }
        return rc;
    }
    u64 total = 0;
    m.used = process_used();
    svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    m.total = total;
    const uint64_t need = m.need, free = m.total > m.used ? m.total - m.used : 0;
    bool quick = false;
    if (!map_fits(&m)) {
        /* gpu_map_quick: a small block that leaves what the waits would
           leave in the end is mapped without them (o2n/gpumap.h). */
        quick = quick_ok && g_map_quick &&
                o2n_gpu_map_now(m.used, m.total, m.need, m.keep, GPU_MAP_WAIT_KEEP);
        if (quick) {
            m.keep = GPU_MAP_WAIT_KEEP;
            __atomic_add_fetch(&g_map_quick_n, 1, __ATOMIC_RELAXED);
        } else {
            map_wait(&m, slot);
        }
    }
    if (m.need && !map_fits(&m)) {
        const bool told = h->warned;
        h->warned = true;
        if (!told) {
            O2N_ERR("NVN: memory pool %u: 0x%lx bytes at pool offset 0x%lx cannot be mapped for the "
                    "GPU: %lu MiB more are needed, with %lu of %lu MiB used and %lu MiB kept for "
                    "the game. What uses them is not drawn. (Once for each pool.)",
                    slot, LU(size), LU(addr - (uint64_t)(uintptr_t)h->cpu), LU(m.need >> 20),
                    LU(m.used >> 20), LU(m.total >> 20), LU(m.keep >> 20));
        }
        return k_fail;
    }
    const uint64_t start = armGetSystemTick();
    if (quick) {
        /* Another thread can be faster. A try, since o2n_commit_range keeps
           its first failure for the crash report. */
        uint64_t failed = 0;
        const uint32_t rc = o2n_commit_try_range(&g_o2n_commit, addr, size, &failed);
        if (rc && o2n_commit_rc_waits(rc)) {
            __atomic_add_fetch(&g_map_quick_back, 1, __ATOMIC_RELAXED);
            return gpu_commit_lazy(h, slot, addr, size, false);
        }
    }
    const uint32_t rc = o2n_commit_range(&g_o2n_commit, addr, size); /* the rest, and zin */
    /* Compressed chunks and the kernel take time as well, which no line above
       has, and a quick map has no other line. */
    static uint32_t told;
    bool slow;
    const uint64_t ms = map_ms(start, &told, &slow);
    if (slow) {
        O2N_INFO("NVN: memory pool %u: it took %lu KiB of fresh memory, and mapping that for the "
                 "GPU lasted %lu ms (when it began %lu KiB were free%s; 0x%x)",
                 slot, LU(need >> 10), LU(ms), LU(free >> 10),
                 quick ? ", made at once (gpu_map_quick)" : "", rc);
    }
    if (rc) {
        O2N_ERR("NVN: memory pool %u: 0x%lx bytes that lazy memory had left out could not be "
                "mapped: 0x%x", slot,
                LU(size), rc);
    }
    return rc;
}

/* Gets the memory at [addr, addr + size) mapped for a GPU block over it: the
   GPU cannot fault pages in. 0, or an error result (logged) when there is no
   room. */
static uint32_t gpu_commit(NvnPoolHost *h, uint32_t slot, uint64_t addr, uint64_t size)
{
    if (o2n_commit_inside(&g_o2n_commit, addr)) {
        return gpu_commit_lazy(h, slot, addr, size, true);
    }
    const uint64_t gb = gb_need(addr, size);
    return gb ? gpu_commit_back(slot, addr, size, gb) : 0;
}

/* The two for the virtual pools (nvn_vpool.c): how much of a range the GPU
   cannot use yet, and to change that. */
uint64_t o2n_nvn_uncommitted(uint64_t addr, uint64_t size)
{
    const bool lazy = o2n_commit_inside(&g_o2n_commit, addr);
    return lazy ? o2n_commit_unmapped(&g_o2n_commit, addr, size) : gb_need(addr, size);
}

uint32_t o2n_nvn_commit(NvnPoolHost *pool, uint32_t slot, uint64_t addr, uint64_t size)
{
    return gpu_commit(pool, slot, addr, size);
}

/* gpu_map_quick */
BOOT_OPTION(o2n_nvn_set_map_quick, bool, g_map_quick)

static uint64_t g_nvn_blocks_made; /* partial blocks made so far, for the frame pacing report */

/* --- gpu_pool_premap (nvn_premap.h) ---------------------------------------------
 *
 * A pool gets its GPU block at its first use, in the middle of a draw's
 * replay. With this setting a small pool may get it when the game makes the
 * pool. The block then waits in a list, oldest first, until the first use
 * takes it over. Nobody knows its address before that, so one that waits too
 * long, or stands in the way when memory is short, just goes. All on the
 * service thread, but for o2n_nvn_premap_offer. */

static struct {
    struct {
        DkMemBlock mb;
        uint32_t slot, flags, frame; /* its pool, DkMemBlockFlags_*, made in */
    } wait[O2N_PREMAP_BLOCKS];
    uint32_t n;
    O2nPremapSpent spent;
    uint32_t shut; /* the frame in which game threads need not ask any more */
    uint64_t made, used, dropped;
} g_early = {.shut = UINT32_MAX};

BOOT_OPTION(o2n_nvn_set_premap, bool, g_premap_on)

/* frame_gen (o2n/lsfg.h): set at boot; cleared for the run when frame
   generation cannot work (no prepared shaders, an error). */
static bool g_frame_gen_on;
static uint64_t g_fg_pairs; /* game frames shown as a generated + real pair */

BOOT_OPTION(o2n_nvn_set_frame_gen, bool, g_frame_gen_on)

void o2n_nvn_premap_stats(uint64_t *made, uint64_t *used, uint64_t *dropped)
{
    *made = RLX(g_early.made);
    *used = RLX(g_early.used);
    *dropped = RLX(g_early.dropped);
}

/* The driver or a game thread is out of memory. Any thread. */
static bool memory_wanted(void)
{
    return RLX(g_o2n_commit.oom_want) || __atomic_load_n(&g_nv_oom, __ATOMIC_ACQUIRE);
}

/* On game threads: whether it is worth a service call to ask for a block. */
bool o2n_nvn_premap_offer(void)
{
    return g_premap_on && !memory_wanted() && RLX(g_early.shut) != RLX(g_o2n_gfx.frames);
}

/* Takes entry i off the list; its block is the caller's. */
static DkMemBlock early_out(uint32_t i)
{
    const DkMemBlock mb = g_early.wait[i].mb;
    __atomic_store_n(&g_nvn.pools[g_early.wait[i].slot - 1].premap, NULL, __ATOMIC_RELEASE);
    g_early.n--;
    memmove(&g_early.wait[i], &g_early.wait[i + 1], (g_early.n - i) * sizeof(g_early.wait[0]));
    return mb;
}

static void early_drop(uint32_t i)
{
    dkMemBlockDestroy(early_out(i));
    __atomic_add_fetch(&g_early.dropped, 1, __ATOMIC_RELAXED);
}

/* Drops the blocks that have waited for age frames or more. False: none. */
static bool early_trim(uint32_t frame, uint32_t age)
{
    const uint32_t n = g_early.n;
    while (g_early.n && frame - g_early.wait[0].frame >= age) {
        early_drop(0);
    }
    return g_early.n != n;
}

/* Pool slot is used, or not to be used as a whole: its block, if one waits,
   becomes the pool's (true) or goes. */
static bool early_settle(uint32_t slot, bool use)
{
    NvnPoolHost *const h = &g_nvn.pools[slot - 1];
    if (!h->premap) {
        return false;
    }
    uint32_t i = 0;
    while (g_early.wait[i].slot != slot) {
        i++;
    }
    /* Other blocks over the pool came first, or their memory is needed. */
    if (!use || h->state || h->part.list || h->virt.alias || h->back.cut_hi || memory_wanted()) {
        early_drop(i);
        return false;
    }
    const uint32_t flags = g_early.wait[i].flags;
    h->noimage = !(flags & DkMemBlockFlags_Image);
    pool_publish_block(slot, h, early_out(i), flags);
    __atomic_add_fetch(&g_early.used, 1, __ATOMIC_RELAXED);
    return true;
}

/* Whether the process is down to what the GPU maps leave the game. */
static bool memory_low(void)
{
    u64 used, total;
    return memory_wanted() ||
           R_FAILED(svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0)) ||
           R_FAILED(svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0)) ||
           total <= used || total - used <= GPU_MAP_HEADROOM;
}

/* Makes the block of pool slot and puts it in the list, which has room. */
static void early_make(uint32_t slot, NvnPoolHost *h, uint32_t frame)
{
    DkMemBlockMaker mk;
    dkMemBlockMakerDefaults(&mk, g_nvn.dev, (uint32_t)h->size);
    mk.storage = h->cpu;
    mk.flags = pool_dk_flags(h) | (o2n_nvn_own_images() ? 0 : DkMemBlockFlags_Image);
    g_space_pool = slot;
    g_premap_making = true;
    const DkMemBlock mb = memblock_create(&mk);
    g_premap_making = false;
    if (!mb) {
        return;
    }
    const uint32_t i = g_early.n++;
    g_early.wait[i].mb = mb;
    g_early.wait[i].slot = slot;
    g_early.wait[i].flags = mk.flags;
    g_early.wait[i].frame = frame;
    __atomic_store_n(&h->premap, mb, __ATOMIC_RELEASE);
    __atomic_add_fetch(&g_early.made, 1, __ATOMIC_RELAXED);
}

/* NC_POOL_BLOCK a[1] 3: the game has made pool slot. */
static void pool_premap(uint32_t slot)
{
    NvnPoolHost *const h = &g_nvn.pools[slot - 1];
    const uint64_t cpu = (uintptr_t)h->cpu, last = cpu + h->size - 1;
    const bool fresh = !h->premap && !h->state && !h->part.list && !h->virt.alias &&
                       !h->back.cut_hi && !h->back.dropped;
    if (!g_premap_on || !g_nvn.dev || !fresh || !o2n_premap_fits(h->flags, cpu, h->size)) {
        return;
    }
    const uint32_t frame = RLX(g_o2n_gfx.frames);
    const uint64_t begun = armGetSystemTick();
    bool left = o2n_premap_left(&g_early.spent, frame);
    if (memory_low()) {
        early_trim(frame, 0);
        return;
    }
    if (left && g_early.n < O2N_PREMAP_BLOCKS) {
        g_early.spent.tries++;
        /* Nothing may have to be mapped for it, nor go back to the system
           under it. These checks take time too. */
        if (!o2n_nvn_may_drop(cpu) && !o2n_nvn_may_drop(last) &&
            !o2n_nvn_uncommitted(cpu, h->size) && !memory_wanted() &&
            g_early.spent.ns + armTicksToNs(armGetSystemTick() - begun) < O2N_PREMAP_FRAME_NS) {
            early_make(slot, h, frame);
        }
        g_early.spent.ns += armTicksToNs(armGetSystemTick() - begun);
        left = o2n_premap_left(&g_early.spent, frame);
    } else {
        left = false;
    }
    if (!left) {
        __atomic_store_n(&g_early.shut, frame, __ATOMIC_RELAXED);
    }
}

/* --- GPU blocks over pools ----------------------------------------------------- */

/* A deko3d block over [off, off + size) of pool slot, for its tag in the
   address space list. *flags: what it was made with. The runtime's own image
   mappings are preferred (o2n_nvn_own_images: no compressible mapping, and a
   generic one only for a first texture). Without them deko3d makes its
   mappings (DkMemBlockFlags_Image), and where that fails the block still
   serves buffers. */
static DkMemBlock pool_memblock(uint32_t slot, const NvnPoolHost *h, uint64_t off, uint64_t size,
                                uint32_t *flags)
{
    DkMemBlockMaker mk;
    dkMemBlockMakerDefaults(&mk, g_nvn.dev, (uint32_t)size);
    mk.storage = h->cpu + off;
    mk.flags = pool_dk_flags(h) | (o2n_nvn_own_images() ? 0 : DkMemBlockFlags_Image);
    g_space_pool = slot;
    DkMemBlock mb = memblock_create(&mk);
    if (!mb && (mk.flags & DkMemBlockFlags_Image)) {
        mk.flags &= ~DkMemBlockFlags_Image;
        g_space_pool = slot;
        mb = memblock_create(&mk);
    }
    *flags = mk.flags;
    return mb;
}

/* The partial block of h that holds [off, end), NULL if none does. */
static NvnRange *range_find(const NvnPoolHost *h, uint64_t off, uint64_t end)
{
    /* Its window names the largest block there: nearly always the one. */
    NvnRange *r = h->part.win[off >> NVN_RANGE_SHIFT];
    if (!r || off < r->lo || end > r->hi) {
        for (r = h->part.list; r && (off < r->lo || end > r->hi); r = r->next) {
        }
    }
    return r;
}

/* Puts the new block r in the pool's list and names it in its windows where
   it is the largest. A block it covers stays mapped, listed and in the
   index: addresses in it are in use. */
static void range_publish(uint32_t slot, NvnPoolHost *h, NvnRange *r)
{
    const uint64_t size = r->hi - r->lo;
    o2n_nvn_gpu_span_add(slot, r->gpu, size, r->lo); /* before a window names it */
    r->next = h->part.list;
    h->part.list = r;
    for (uint64_t at = r->lo; at < r->hi; at += 1ull << NVN_RANGE_SHIFT) {
        NvnRange **win = &h->part.win[at >> NVN_RANGE_SHIFT];
        const NvnRange *was = *win;
        if (!was) {
            const uint64_t left = h->size - at;
            h->part.win_bytes += left < (1ull << NVN_RANGE_SHIFT) ? left : 1ull << NVN_RANGE_SHIFT;
        }
        if (!was || was->hi - was->lo < size) {
            __atomic_store_n(win, r, __ATOMIC_RELEASE);
        }
    }
    h->part.n++;
    h->part.bytes += size;
    g_nvn.pool_bytes += size;
    g_nvn_blocks_made++;
}

/* The partial block of pool slot that holds [off, off + size), made in whole
   windows (NVN_RANGE_SHIFT) if there is none. NULL: not possible. Service
   thread. */
static NvnRange *range_get(uint32_t slot, uint64_t off, uint64_t size)
{
    NvnPoolHost *const h = &g_nvn.pools[slot - 1];
    size = size ? size : 1;
    if (!h->used || !h->cpu || (h->flags & NVN_POOL_VIRTUAL)) {
        return NULL;
    }
    const bool inside = off < h->size && size <= h->size - off;
    if (!inside || (((uintptr_t)h->cpu | h->size) & 0xFFF)) {
        return NULL;
    }
    const uint64_t window = 1ull << NVN_RANGE_SHIFT;
    if (!h->part.win) {
        const uint32_t n = (uint32_t)((h->size + window - 1) >> NVN_RANGE_SHIFT);
        NvnRange **win = calloc(n, sizeof(*win));
        if (!win) {
            return NULL;
        }
        h->part.nwin = n;
        __atomic_store_n(&h->part.win, win, __ATOMIC_RELEASE);
    }
    NvnRange *r = range_find(h, off, off + size);
    if (r) {
        return r;
    }
    if (make_device(g_nvn.origin, g_nvn.depth) != 0) {
        return NULL;
    }
    const uint64_t lo = off & ~(window - 1);
    uint64_t hi = (off + size + window - 1) & ~(window - 1);
    hi = hi < h->size ? hi : h->size;
    if (hi - lo > 0xFFFFF000ull) {
        ONCE("NVN: deko3d has no memory blocks past 4 GiB, which a texture or buffer here would "
             "need");
        return NULL;
    }
    const uint64_t start = armGetSystemTick();
    if (gpu_commit(h, slot, (uint64_t)(uintptr_t)h->cpu + lo, hi - lo) != 0) {
        return NULL;
    }
    const bool own = o2n_nvn_own_images();
    uint32_t flags;
    DkMemBlock mb = pool_memblock(slot, h, lo, hi - lo, &flags);
    if (!mb) {
        O2N_ERR("NVN: memory pool %u: no deko3d block could be made for its part 0x%lx..0x%lx",
                slot, LU(lo), LU(hi));
        return NULL;
    }
    pool_attr_check(slot, h->cpu + lo, hi - lo, flags);
    r = calloc(1, sizeof(*r));
    if (!r) {
        dkMemBlockDestroy(mb);
        return NULL;
    }
    r->lo = lo;
    r->hi = hi;
    r->mb = mb;
    r->gpu = dkMemBlockGetGpuAddr(mb);
    r->image = flags & DkMemBlockFlags_Image;
    range_publish(slot, h, r);
    g_blk_ticks += armGetSystemTick() - start;
    const uint32_t made = h->part.n;
    if (made <= 4 || !(made & (made - 1))) {
        O2N_INFO("NVN: memory pool %u: GPU block %u is made, over pool offsets 0x%lx..0x%lx%s; mapped now: "
                 "%lu of %lu MiB of this pool, %lu MiB of lazy memory",
                 slot, h->part.n, LU(lo), LU(hi),
                 r->image || own ? "" : " (without deko3d's image mappings)",
                 LU(h->part.win_bytes >> 20), LU(h->size >> 20),
                 LU(o2n_commit_bytes(&g_o2n_commit) >> 20));
    }
    return r;
}

/* --- diagnostics: what a GPU fault report looks up ----------------------------
 *
 * Kept while all is well, so that a fault can be told from its address: GPU
 * ranges that came and went, the targets written lately, and all writes in
 * order. "submits" is always submits_all at that time. Service thread, but
 * blocks can also come and go on others. */

static inline uint32_t queue_index(const NvnQueueHost *q)
{
    return (uint32_t)(q - g_nvn.queues);
}

static uint64_t submits_all(void)
{
    uint64_t n = 0;
    for (const NvnQueueHost *q = g_nvn.queues; q < g_nvn.queues + NVN_MAX_QUEUES; q++) {
        n += q->submits;
    }
    return n;
}

uint64_t o2n_nvn_submits_all(void)
{
    return submits_all();
}

/* A fault address is near a range when it is in it, this far behind its end
   (writes past the end), or this far ahead of its start. */
#define SPACE_NEAR_BELOW (64ull << 20)
#define SPACE_NEAR_ABOVE (4ull << 20)

/* Whether addr is near [lo, lo + size); *d: how far off, 0 inside. */
static bool near_range(uint64_t addr, uint64_t lo, uint64_t size, uint64_t *d)
{
    const uint64_t end = lo + size;
    if (addr < lo) {
        *d = lo - addr;
        return *d < SPACE_NEAR_ABOVE;
    }
    if (addr < end) {
        *d = 0;
        return true;
    }
    *d = addr - end + 1;
    return *d <= SPACE_NEAR_BELOW;
}

/* Where [lo, lo + size) lies from addr, in words. */
static void near_text(char *s, size_t n, uint64_t addr, uint64_t lo, uint64_t size)
{
    if (addr < lo) {
        snprintf(s, n, "starts 0x%lx above it", LU(lo - addr));
    } else if (addr < lo + size) {
        snprintf(s, n, "holds it at +0x%lx", LU(addr - lo));
    } else {
        snprintf(s, n, "ends 0x%lx below it", LU(addr - (lo + size)));
    }
}

/* The NEAREST_MAX entries with the smallest keys, in order; among equals the
   one put first. */
#define NEAREST_MAX 32u
typedef struct {
    uint32_t n;
    struct {
        uint64_t key;
        uint32_t id;
    } e[NEAREST_MAX];
} Nearest;

static void nearest_put(Nearest *l, uint32_t max, uint64_t key, uint32_t id)
{
    if (l->n == max) {
        if (l->e[max - 1].key <= key) {
            return;
        }
        l->n--;
    }
    uint32_t i = l->n++;
    for (; i && l->e[i - 1].key > key; i--) {
        l->e[i] = l->e[i - 1];
    }
    l->e[i].key = key;
    l->e[i].id = id;
}

/* The last GPU ranges that went, for gpu_addr_describe: a fault there is
   work that ran after they had gone. slot: the pool whose block it was, 0
   for an image mapping of the runtime's, GONE_ANY for any other deko3d block
   (__wrap_dkMemBlockDestroy). */
#define GONE_N 512
#define GONE_ANY UINT32_MAX
static struct {
    uint64_t gpu, size, submits;
    uint32_t slot;
} g_gone[GONE_N];
static uint32_t g_gone_n;

/* The last render targets bound, an entry for each texture, image and view;
   the one bound longest ago makes room. They are described as they were
   then: before a fault the slot may get another texture, and the memory of
   the record may be used again. The flight recorder alone does not do, as
   its window can start after the pass that faulted. */
typedef struct {
    uint64_t img, bytes;       /* its image */
    uint64_t first, last;      /* records */
    uint64_t submits, binds;   /* binds 0: the entry is free */
    uint32_t tex, queue;
    uint32_t w, h, fmt, vfmt;  /* vfmt: the view's own format, or 0 */
    uint16_t level, layer;
} SeenTarget;
#define DEPTH_SEEN_N 32u
#define COLOR_SEEN_N 64u
#define COLOR_LOG_MAX 12u
static SeenTarget g_depth_seen[DEPTH_SEEN_N], g_color_seen[COLOR_SEEN_N];

static uint64_t tex_img_gpu(const NvnTexHost *t);

static void target_note(SeenTarget *list, uint32_t n, const NvnQueueHost *q, uint32_t tex,
                        const SeenTarget *view)
{
    const NvnTexHost *t = nvn_tex_host(tex);
    const uint64_t img = tex_img_gpu(t);
    SeenTarget *e = NULL, *oldest = list;
    uint64_t oldest_at = UINT64_MAX;
    for (SeenTarget *s = list; s < list + n && !e; s++) {
        if (s->binds && s->tex == tex && s->img == img && s->vfmt == view->vfmt &&
            s->level == view->level && s->layer == view->layer) {
            e = s;
        }
        const uint64_t at = s->binds ? s->last + 1 : 0;
        if (at < oldest_at) {
            oldest_at = at;
            oldest = s;
        }
    }
    if (!e) {
        e = oldest;
        *e = *view;
        e->tex = tex;
        e->img = img;
        e->first = q->records;
        if (t) {
            e->bytes = t->ibytes;
            e->w = t->width;
            e->h = t->height;
            e->fmt = t->format;
        }
    }
    e->binds++;
    e->last = q->records;
    e->queue = queue_index(q) + 1;
    e->submits = submits_all();
}

static void depth_seen_note(const NvnQueueHost *q, uint32_t tex)
{
    static const SeenTarget whole;
    target_note(g_depth_seen, DEPTH_SEEN_N, q, tex, &whole);
}

/* Colour targets, and whatever else writes textures: clears, copies,
   resolves. */
static void color_seen_note(const NvnQueueHost *q, uint32_t tex, const NvnView *v)
{
    const SeenTarget view = {
        .vfmt = (v->set & NVN_VIEW_FORMAT) ? v->format : 0,
        .level = (uint16_t)((v->set & NVN_VIEW_LEVELS) ? v->base_level : 0),
        .layer = (uint16_t)((v->set & NVN_VIEW_LAYERS) ? v->min_layer : 0),
    };
    target_note(g_color_seen, COLOR_SEEN_N, q, tex, &view);
}

/* For a fault report: who bound the target, when and how often. */
#define SEEN_USE_MAX 160u
static void seen_use(char text[SEEN_USE_MAX], const SeenTarget *s, uint64_t submits_now)
{
    snprintf(text, SEEN_USE_MAX,
             "queue %u records %lu..%lu (%lu binds), last %lu submits before", s->queue,
             LU(s->first), LU(s->last), LU(s->binds), LU(submits_now - s->submits));
}

/* In a fault report: the colour textures of that list near addr, nearest
   first. */
static void color_seen_log(uint64_t addr)
{
    Nearest near = {0};
    for (uint32_t i = 0; i < COLOR_SEEN_N; i++) {
        const SeenTarget *s = &g_color_seen[i];
        uint64_t d;
        if (s->binds && s->img && near_range(addr, s->img, s->bytes, &d)) {
            nearest_put(&near, COLOR_LOG_MAX, d, i);
        }
    }
    const uint64_t now = submits_all();
    for (uint32_t i = 0; i < near.n; i++) {
        const SeenTarget *s = &g_color_seen[near.e[i].id];
        char rel[64], as[16] = "", use[SEEN_USE_MAX];
        near_text(rel, sizeof(rel), addr, s->img, s->bytes);
        seen_use(use, s, now);
        if (s->vfmt) {
            snprintf(as, sizeof(as), " as 0x%x", s->vfmt);
        }
        O2N_ERR("NVN:   written lately: texture %u (%ux%u format 0x%x%s L%u/%u) image "
                "0x%lx+0x%lx %s, %s",
                s->tex, s->w, s->h, s->fmt, as, s->level, s->layer, LU(s->img), LU(s->bytes), rel,
                use);
    }
    if (!near.n) {
        O2N_ERR("NVN:   none of the colour textures drawn into of late is close to it");
    }
}

typedef struct {
    uint32_t w, h, format;
} TexFacts;

/* For the lines: a slot's size and format, zeros if it has no texture. */
static TexFacts tex_facts(uint32_t slot)
{
    const NvnTexHost *t = slot ? nvn_tex_host(slot) : NULL;
    return t ? (TexFacts){t->width, t->height, t->format} : (TexFacts){0, 0, 0};
}

/* And all of the depth targets, by their last bind, the newest at the end. */
static void depth_seen_log(void)
{
    _Static_assert(DEPTH_SEEN_N <= NEAREST_MAX, "all depth targets listed");
    Nearest order = {0};
    for (const SeenTarget *s = g_depth_seen; s < g_depth_seen + DEPTH_SEEN_N; s++) {
        if (s->binds) {
            nearest_put(&order, DEPTH_SEEN_N, s->last, (uint32_t)(s - g_depth_seen));
        }
    }
    const uint64_t now = submits_all();
    for (uint32_t i = 0; i < order.n; i++) {
        const SeenTarget *s = &g_depth_seen[order.e[i].id];
        const TexFacts is = tex_facts(s->tex); /* as it is by now */
        char use[SEEN_USE_MAX];
        seen_use(use, s, now);
        O2N_ERR("NVN:   depth target lately: texture %u (%ux%u format 0x%x) image 0x%lx+0x%lx, %s",
                s->tex, is.w, is.h, is.format, LU(s->img), LU(s->bytes), use);
    }
}

/* The write log: each write the replay sends, in order, with its record and
   the GPU range it may touch (for a target its whole image). The lists above
   have one entry a texture, and lose the older writes of a long window; a
   fault report lists these from the first list the GPU had not finished. */
#define WLOG_DUMP_MAX 800u /* lines of it in a report */
#define WLOG_N 4096u       /* entries: a power of two */
enum { /* what wrote; 0 is none of these */
    W_COLOR = 1, W_DEPTH, W_CLEAR, W_COPY, W_BLIT, W_B2T, W_RESOLVE, W_DLSS, W_REPORT, W_BUF,
    W_KINDS
};
static const char *const k_wlog_name[W_KINDS] = {
    [0] = "?",
    [W_COLOR] = "colour target",
    [W_DEPTH] = "depth target",
    [W_CLEAR] = "texture clear",
    [W_COPY] = "texture copy",
    [W_BLIT] = "texture blit",
    [W_B2T] = "buffer-to-texture copy",
    [W_RESOLVE] = "resolve",
    [W_DLSS] = "DLSS stand-in",
    [W_REPORT] = "report",
    [W_BUF] = "buffer write",
};
typedef struct {
    uint64_t rec, lo, n;     /* n 0: the size is not known */
    uint32_t tex, fmt, vfmt; /* tex 0: a buffer */
    int32_t rx, ry;          /* the region written, if any (rw not 0) */
    uint32_t rw, rh;
    uint16_t w, h;           /* the texture's size */
    uint16_t level, layer;
    uint8_t kind, queue;
} WlogEntry;
static WlogEntry g_wlog[WLOG_N];
static uint64_t g_wlog_n; /* writes logged so far */

static inline WlogEntry *wlog_at(uint64_t i)
{
    return &g_wlog[i & (WLOG_N - 1)];
}

/* Texture tex is written through view v (NULL: as it is), all of it or the
   region r. */
static void wlog_tex(const NvnQueueHost *q, uint8_t kind, uint32_t tex, const NvnView *v,
                     const NvnCopyRegion *r)
{
    const uint32_t set = v ? v->set : 0;
    const NvnTexHost *const t = nvn_tex_host(tex);
    WlogEntry *e = wlog_at(g_wlog_n++);
    *e = (WlogEntry){
        .rec = q->records,
        .lo = tex_img_gpu(t),
        .tex = tex,
        .vfmt = (set & NVN_VIEW_FORMAT) ? v->format : 0,
        .level = (uint16_t)((set & NVN_VIEW_LEVELS) ? v->base_level : 0),
        .layer = (uint16_t)((set & NVN_VIEW_LAYERS) ? v->min_layer : 0),
        .kind = kind,
        .queue = (uint8_t)(queue_index(q) + 1),
    };
    if (t) {
        e->n = t->ibytes;
        e->fmt = t->format;
        e->w = (uint16_t)t->width;
        e->h = (uint16_t)t->height;
    }
    if (r) {
        e->rx = r->x;
        e->ry = r->y;
        e->rw = r->width > 0 ? (uint32_t)r->width : 0;
        e->rh = r->height > 0 ? (uint32_t)r->height : 0;
    }
}

/* n bytes at GPU address a are written, 0 for not known. */
static void wlog_buf(const NvnQueueHost *q, uint8_t kind, uint64_t a, uint64_t n)
{
    *wlog_at(g_wlog_n++) = (WlogEntry){.rec = q->records, .lo = a, .n = n, .kind = kind,
                                       .queue = (uint8_t)(queue_index(q) + 1)};
}

/* One write in a fault report. True: it is near the fault address addr. */
static bool wlog_line(const WlogEntry *e, uint64_t addr)
{
    char what[96] = "", region[64] = "", rel[64] = "";
    if (e->tex) {
        /* The view: its own format, if it has one, and its place. */
        char view[40];
        const int at = e->vfmt ? snprintf(view, sizeof(view), " as 0x%x", e->vfmt) : 0;
        snprintf(view + at, sizeof(view) - (size_t)at, " L%u/%u)", e->level, e->layer);
        snprintf(what, sizeof(what), " texture %u (%ux%u format 0x%x%s", e->tex, e->w, e->h,
                 e->fmt, view);
    }
    if (e->rw) {
        snprintf(region, sizeof(region), " region %d,%d %ux%u", e->rx, e->ry, e->rw, e->rh);
    }
    const uint64_t end = e->lo + e->n;
    const bool known = e->lo && e->n && addr >= e->lo;
    const bool inside = known && addr < end;
    const bool behind = known && !inside && addr - end < SPACE_NEAR_BELOW;
    if (inside) {
        snprintf(rel, sizeof(rel), " <- holds the fault address at +0x%lx", LU(addr - e->lo));
    } else if (behind) {
        snprintf(rel, sizeof(rel), " <- ends 0x%lx below the fault address", LU(addr - end));
    }
    O2N_ERR("NVN:   #%lu %s%s at 0x%lx+0x%lx%s%s", LU(e->rec),
            k_wlog_name[e->kind < W_KINDS ? e->kind : 0], what, LU(e->lo), LU(e->n), region, rel);
    return inside || behind;
}

/* Lists queue qi's writes from record lo on, as far back as the log goes. */
static void wlog_dump(uint32_t qi, uint64_t lo, uint64_t addr)
{
    const uint64_t end = g_wlog_n, oldest = end > WLOG_N ? end - WLOG_N : 0;
    uint64_t start = end;
    while (start > oldest && wlog_at(start - 1)->rec >= lo) {
        start--;
    }
    uint32_t n = 0;
    for (uint64_t i = start; i < end; i++) {
        n += wlog_at(i)->queue == qi + 1;
    }
    O2N_ERR("NVN: queue %u: it sent %u writes since record %lu%s%s", qi + 1, n, LU(lo),
            oldest && start == oldest ? " (more came before them, but the write log no longer has "
                                        "those)" : "",
            n > WLOG_DUMP_MAX ? " (the first ones listed)" : "");
    uint32_t near = 0, left = WLOG_DUMP_MAX;
    for (uint64_t i = start; i < end && left; i++) {
        if (wlog_at(i)->queue == qi + 1) {
            near += wlog_line(wlog_at(i), addr);
            left--;
        }
    }
    O2N_ERR("NVN: queue %u: %u of them went to places close to the fault address", qi + 1, near);
}

/* The last GPU ranges the runtime mapped and unmapped, with where: what was
   at the fault address when the work that faulted was sent need not be what
   is there now. what: O2N_SPACE_* or, for one that went, SPACE_*. */
#define SPACE_N 2048
#define SPACE_LOG_MAX 16u
enum { SPACE_POOL_BLOCK = 3, SPACE_ANY_BLOCK, SPACE_XIMG };
typedef struct {
    uint64_t gpu, size, submits, ra; /* ra: the call that made a block */
    uint32_t slot;
    uint8_t what, gone;
} SpaceNote;
static SpaceNote g_space[SPACE_N];
static uint32_t g_space_n;

static void space_note_at(uint32_t what, uint32_t slot, uint64_t gpu, uint64_t size, uint64_t ra,
                          bool gone)
{
    if (gpu == DK_GPU_ADDR_INVALID || !size) {
        return;
    }
    const uint32_t i = __atomic_fetch_add(&g_space_n, 1, __ATOMIC_RELAXED);
    g_space[i % SPACE_N] = (SpaceNote){.gpu = gpu, .size = size, .submits = submits_all(),
                                       .ra = ra, .slot = slot, .what = (uint8_t)what,
                                       .gone = gone};
}

/* A GPU range came, for the lists of a fault report. */
void o2n_nvn_space_note(uint32_t what, uint32_t slot, uint64_t gpu, uint64_t size)
{
    space_note_at(what, slot, gpu, size, 0, false);
}

/* And one of pool slot that goes. */
void o2n_nvn_gone_note(uint32_t slot, uint64_t gpu, uint64_t size)
{
    const uint32_t i = __atomic_fetch_add(&g_gone_n, 1, __ATOMIC_RELAXED) % GONE_N;
    g_gone[i].gpu = gpu;
    g_gone[i].size = size;
    g_gone[i].slot = slot;
    g_gone[i].submits = submits_all();
    if (slot == GONE_ANY) {
        space_note_at(SPACE_ANY_BLOCK, 0, gpu, size, 0, true);
    } else {
        space_note_at(slot ? SPACE_POOL_BLOCK : SPACE_XIMG, slot, gpu, size, 0, true);
    }
}

/* What a noted range was. */
static void space_what(const SpaceNote *s, char *out, size_t n)
{
    char maker[48];
    if (s->what == O2N_SPACE_BLOCK) {
        o2n_gate_describe(s->ra, maker, sizeof(maker));
        if (!s->slot) {
            snprintf(out, n, "a deko3d block made by the runtime itself (in %s)", maker);
        } else {
            snprintf(out, n, "a block of pool %u (made at %s)", s->slot, maker);
        }
        return;
    }
    /* The others by their kind, with the pool's slot where %u is. */
    static const char *const k_say[] = {
        [O2N_SPACE_XGENERIC] = "pool %u's block-linear image mapping",
        [O2N_SPACE_XDEPTH] = "pool %u's depth image mapping",
        [SPACE_POOL_BLOCK] = "a block of pool %u",
        [SPACE_ANY_BLOCK] = "a deko3d memory block",
        [SPACE_XIMG] = "an image mapping of the runtime's",
    };
    snprintf(out, n, k_say[s->what <= SPACE_XIMG ? s->what : SPACE_ANY_BLOCK], s->slot);
}

/* In a fault report: the noted ranges near addr, nearest first and the newest
   first among equals. */
static void space_log(uint64_t addr)
{
    const uint32_t made = g_space_n, top = made < SPACE_N ? made : SPACE_N;
    Nearest near = {0};
    uint32_t found = 0;
    for (uint32_t back = 1; back <= top; back++) {
        const uint32_t k = (made - back) % SPACE_N;
        uint64_t d;
        if (near_range(addr, g_space[k].gpu, g_space[k].size, &d)) {
            found++;
            nearest_put(&near, SPACE_LOG_MAX, d, k);
        }
    }
    const uint64_t now = submits_all();
    for (uint32_t i = 0; i < near.n; i++) {
        const SpaceNote *s = &g_space[near.e[i].id];
        char what[128], rel[64];
        space_what(s, what, sizeof(what));
        near_text(rel, sizeof(rel), addr, s->gpu, s->size);
        O2N_ERR("NVN:   %s 0x%lx..0x%lx: %s, %s %lu submits before",
                s->gone ? "unmapped" : "mapped", LU(s->gpu), LU(s->gpu + s->size), rel, what,
                LU(now - s->submits));
    }
    if (!near.n) {
        O2N_ERR("NVN:   of the last %u changes the runtime made to GPU mappings, none was near it",
                top);
    } else if (found > near.n) {
        O2N_ERR("NVN:   (left out here: %u more out of the %u newest around it)",
                found - near.n, top);
    }
}

/* In a fault report: the images nearest addr of all textures the runtime
   still has a record of. A write past an image's end faults behind its
   mapping. */
#define IMG_NEAR_MAX 6u
static void img_near_log(uint64_t addr)
{
    Nearest near = {0};
    for (uint32_t b = 0; b < NVN_TEX_BLOCKS; b++) {
        const NvnTexHost *t = __atomic_load_n(&g_nvn.tex[b], __ATOMIC_ACQUIRE);
        for (uint32_t i = 0; t && i < NVN_TEX_BLOCK; i++, t++) {
            const uint64_t img = tex_img_gpu(t);
            uint64_t d;
            if (img && t->ibytes && near_range(addr, img, t->ibytes, &d)) {
                nearest_put(&near, IMG_NEAR_MAX, d, b * NVN_TEX_BLOCK + i + 1);
            }
        }
    }
    for (uint32_t i = 0; i < near.n; i++) {
        const uint32_t slot = near.e[i].id;
        const NvnTexHost *t = nvn_tex_host(slot);
        const uint64_t img = tex_img_gpu(t);
        char rel[64];
        near_text(rel, sizeof(rel), addr, img, t->ibytes);
        O2N_ERR("NVN:   0x%lx..0x%lx is an image: %s, of texture %u (%ux%u format 0x%x, pool %u "
                "+0x%lx, %s)",
                LU(img), LU(img + t->ibytes), rel, slot, t->width, t->height, t->format, t->pool,
                LU(t->poff), !t->used ? "freed" : t->fini ? "finalized, kept" : "live");
    }
    if (!near.n) {
        O2N_ERR("NVN:   and no texture's image is near it");
    }
}

/* All dkMemBlockDestroy calls come here (app/Makefile): the block is noted,
   unless the one before was noted for the same address, with its pool. */
void __real_dkMemBlockDestroy(DkMemBlock mb);
void __wrap_dkMemBlockDestroy(DkMemBlock mb)
{
    if (mb) {
        const DkGpuAddr gpu = dkMemBlockGetGpuAddr(mb);
        const uint32_t size = dkMemBlockGetSize(mb), n = __atomic_load_n(&g_gone_n, __ATOMIC_RELAXED);
        const bool noted = n && g_gone[(n - 1) % GONE_N].gpu == gpu;
        if (!noted && size && gpu != DK_GPU_ADDR_INVALID) {
            o2n_nvn_gone_note(GONE_ANY, gpu, size);
        }
    }
    __real_dkMemBlockDestroy(mb);
}

/* --- the life of a pool's blocks and textures ----------------------------------- */

static uint32_t pool_block(uint32_t slot, bool destroy);

/* Frees all partial blocks of a pool. */
static void ranges_destroy(NvnPoolHost *h)
{
    const uint32_t slot = (uint32_t)(h - g_nvn.pools) + 1;
    for (NvnRange *r = h->part.list, *next; r; r = next) {
        next = r->next;
        o2n_nvn_ximg_destroy(r->ximg);
        /* Right before the destroy, whose wrap then leaves it out. */
        o2n_nvn_gone_note(slot, r->gpu, r->hi - r->lo);
        dkMemBlockDestroy(r->mb);
        g_nvn.pool_bytes -= r->hi - r->lo;
        free(r);
    }
    h->part.list = NULL;
    free(__atomic_exchange_n(&h->part.win, NULL, __ATOMIC_RELEASE));
    h->part.nwin = h->part.n = 0;
    h->part.bytes = h->part.win_bytes = 0;
}

/* Counts the changes to the GPU blocks: raw global memory's tables follow
   them (raw_refresh). */
static uint32_t g_raw_gen = 1;

/* The mark of a block in that index that does not start on a page of its pool. */
#define SPAN_OFF_NONE UINT32_MAX

/* A GPU block of pool slot, size bytes from pool offset off, goes into the
   index of GPU blocks. If the index does not take it (it is full; blocks
   never overlap) every lookup it cannot answer walks the pools. Service
   thread. */
void o2n_nvn_gpu_span_add(uint32_t slot, uint64_t gpu, uint64_t size, uint64_t off)
{
    __atomic_add_fetch(&g_raw_gen, 1, __ATOMIC_RELEASE);
    const uint64_t page = off >> 12;
    const bool fits = !(off & 0xFFF) && page < SPAN_OFF_NONE;
    if (!gpu || !size ||
        o2n_spanset_add(&g_nvn_gpu_spans, gpu, gpu + size, slot,
                        fits ? (uint32_t)page : SPAN_OFF_NONE)) {
        return;
    }
    static bool full;
    if (full) {
        return;
    }
    full = true;
    O2N_INFO("NVN: the index of GPU memory blocks is full (%u; first left out: pool %u's at GPU "
             "0x%lx, 0x%lx bytes): buffer addresses in 2 MiB pieces that pools share are looked up "
             "by a walk over all pools",
             g_nvn_gpu_spans.n, slot, LU(gpu), LU(size));
}

/* All blocks of pool slot leave the index. */
void o2n_nvn_gpu_span_drop(uint32_t slot)
{
    __atomic_add_fetch(&g_raw_gen, 1, __ATOMIC_RELEASE);
    (void)o2n_spanset_drop(&g_nvn_gpu_spans, slot);
}

/* Finalized textures whose images are kept, for commands the game recorded
   before (o2n/texkeep.h). Service thread. */
static O2nTexKeep g_tex_keep;

/* tex_init looks for a free texture slot from this index on; all before it
   are taken. From the start it would look at thousands under the lock.
   Service thread. */
static uint32_t g_tex_low;

static void tex_free(uint32_t slot)
{
    NvnTexHost *const h = nvn_tex_host(slot);
    if (h) {
        h->fini = h->ok = 0;
        __atomic_store_n(&h->used, 0, __ATOMIC_RELEASE);
        g_tex_low = slot - 1 < g_tex_low ? slot - 1 : g_tex_low;
    }
}

/* nvnTextureFinalize, in its place in the queue. A texture with an image is
   kept until O2N_TEX_KEEP others were finalized after it. */
static void tex_fini(uint32_t slot)
{
    NvnTexHost *const h = nvn_tex_host(slot);
    if (h && !h->fini) {
        uint32_t gone = slot;
        if (h->ok) {
            h->fini = 1;
            gone = o2n_tex_keep_add(&g_tex_keep, slot); /* 0: none yet */
        }
        tex_free(gone);
    }
}

/* For o2n_tex_keep_drop: frees a kept texture in pool *arg, whose memory
   goes. */
static bool tex_kept_in_pool(uint32_t slot, void *arg)
{
    const uint32_t *pool = arg;
    const NvnTexHost *h = nvn_tex_host(slot);
    const bool in = h && h->pool == *pool;
    if (in) {
        tex_free(slot);
    }
    return in;
}

/* The GPU address of [off, off + size) of pool slot: in the block over the
   whole pool, else in a partial one, made if needed. 0: not possible. A
   shader code pool's address only names its shaders (nvn_priv.h
   NVN_SHADER_POOL_GPU); with data it is one the GPU can read. */
static uint64_t range_gpu(uint32_t slot, uint64_t off, uint64_t size, bool data)
{
    if (slot - 1u >= NVN_MAX_POOLS) {
        return 0;
    }
    NvnPoolHost *h = &g_nvn.pools[slot - 1];
    if (!h->state && (h->flags & (NVN_POOL_SHADER_CODE | NVN_POOL_VIRTUAL))) {
        pool_block(slot, false); /* the name, or a virtual pool's address range */
    }
    early_settle(slot, true);
    const bool named = data && (h->flags & NVN_POOL_SHADER_CODE);
    if (h->state != 1 || named) {
        const NvnRange *r = range_get(slot, off, size);
        return r ? r->gpu + (off - r->lo) : 0;
    }
    if (off >= h->size) {
        return 0;
    }
    if (h->virt.pool) {
        (void)o2n_nvn_vpool_ensure(slot, off, size); /* runs that wait for a first use */
    }
    return h->gpu + off;
}

/* The stand-in: one zeroed block for all buffers whose memory could not be
   mapped (no room). With no address the game's commands would go to 0, which
   fails the GPU channel, and everything after it is lost. So the GPU reads
   zeros, or what another such buffer's commands wrote there; the CPU's
   writes never get to it. */
#define STANDIN_SIZE (8u << 20) /* and no larger buffer */
static DkMemBlock g_standin;
static uint32_t g_standin_uses; /* buffers that got it */
static bool g_standin_tried;

/* Its GPU address, 0 if there is no memory for it (tried once). */
static uint64_t standin_block(void)
{
    if (!g_standin && !g_standin_tried) {
        g_standin_tried = true;
        DkMemBlockMaker mk;
        dkMemBlockMakerDefaults(&mk, g_nvn.dev, STANDIN_SIZE);
        mk.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
        g_standin = memblock_create(&mk);
        if (!g_standin) {
            O2N_ERR("NVN: no memory for the block that stands in for buffers without any");
            return 0;
        }
        memset(dkMemBlockGetCpuAddr(g_standin), 0, STANDIN_SIZE);
    }
    return g_standin ? dkMemBlockGetGpuAddr(g_standin) : 0;
}

/* The address for a buffer at [off, off + size) of pool slot that got none. */
static uint64_t standin_gpu(uint32_t slot, uint64_t off, uint64_t size)
{
    if (size > STANDIN_SIZE) {
        ONCE("NVN: no GPU memory for a buffer of 0x%lx bytes, and the stand-in block is smaller: "
             "it gets the address 0",
             LU(size));
        return 0;
    }
    const uint64_t gpu = standin_block();
    if (gpu) {
        const uint32_t n = ++g_standin_uses;
        if (n <= 8 || !(n & (n - 1))) {
            O2N_ERR("NVN: a buffer is bound without memory that the GPU has, number %u (pool %u, "
                    "offset 0x%lx, 0x%lx bytes); it gets the block that all such share, and its "
                    "draw comes out wrong",
                    n, slot, LU(off), LU(size));
        }
    }
    return gpu;
}

/* --- memory given back with its data ------------------------------------------- */

/* Whether chunks at addr can be given back while they hold data, with *lazy
   telling how: lazy memory (o2n_commit_drop), or the game's own with
   own-memory reclaims (o2n_gb_drop). A touch brings either back as zeros. */
static bool can_drop(uint64_t addr, bool *lazy)
{
    *lazy = o2n_commit_inside(&g_o2n_commit, addr);
    return *lazy || (gb_ready() && gb_own_on() && addr - g_o2n_gb.base < g_o2n_gb.size);
}

/* Whether a partial block of the pool lies under any of [lo, hi) (CPU
   addresses). Chunks there stay: the kernel keeps memory a device maps. */
static bool under_range(const NvnPoolHost *h, uint64_t lo, uint64_t hi)
{
    const uint64_t cpu = (uint64_t)(uintptr_t)h->cpu;
    for (const NvnRange *r = h->part.list; r; r = r->next) {
        if (cpu + r->lo < hi && cpu + r->hi > lo) {
            return true;
        }
    }
    return false;
}

/* The runtime never runs the game's shader code: it has translated shaders
   in its pack. So once nvnProgramSetShaders has a key for all the code in a
   chunk of a shader code pool, the chunk is given back. Such a pool has no
   block over all of it, and chunks with data in partial blocks stay. A
   shader that is set again gets its key from the table, by GPU address or
   (a pool made again on the same memory) by CPU address, and is not hashed
   from the zeros there now.

   NvnPoolHost.seen has a bit for each 256 bytes of code that has a key.
   Sizes are rounded up, which is only right if code starts at multiples of
   256: the first that does not ends this for the run. */
#define SEEN_UNIT 256u
static bool g_seen_off;

/* The shader code pool that holds [addr, addr + size), NULL if none. */
static NvnPoolHost *code_pool(uint64_t addr, uint64_t size)
{
    const uint32_t top = nvn_pools_top();
    for (NvnPoolHost *h = g_nvn.pools; h < g_nvn.pools + top; h++) {
        const uint64_t cpu = (uint64_t)(uintptr_t)h->cpu;
        if (h->used && cpu && !(cpu % SEEN_UNIT) && (h->flags & NVN_POOL_SHADER_CODE) &&
            addr >= cpu && addr + size <= cpu + h->size) {
            return h;
        }
    }
    return NULL;
}

/* Whether all bits of [u, end) are set. */
static bool seen_all(const uint64_t *seen, uint64_t u, uint64_t end)
{
    while (u < end && (seen[u / 64] >> (u % 64) & 1)) {
        u++;
    }
    return u >= end;
}

/* Sets the bits of [u, end), or clears them. */
static void seen_put(uint64_t *seen, uint64_t u, uint64_t end, bool on)
{
    for (; u < end; u++) {
        const uint64_t bit = 1ull << (u % 64);
        seen[u / 64] = on ? seen[u / 64] | bit : seen[u / 64] & ~bit;
    }
}

/* Gives back the chunk of pool h's code at c, if all its code has a key and
   nothing keeps it. */
static void code_chunk_drop(NvnPoolHost *h, uint64_t c, uint64_t chunk, bool lazy)
{
    const uint64_t cpu = (uint64_t)(uintptr_t)h->cpu;
    if (c < cpu || c + chunk > cpu + h->size) {
        return; /* the pool has only a part of it */
    }
    const bool out = lazy ? !o2n_commit_mapped(&g_o2n_commit, c) : o2n_gb_is_out(&g_o2n_gb, c);
    const uint64_t u = (c - cpu) / SEEN_UNIT, end = u + chunk / SEEN_UNIT;
    if (out || under_range(h, c, c + chunk) || !seen_all(h->seen, u, end)) {
        return;
    }
    const bool gone = lazy ? o2n_commit_drop(&g_o2n_commit, c, o2n_heap_unmap) == 0
                           : o2n_gb_drop(&g_o2n_gb, c, chunk, &k_gb_ops) == chunk;
    if (!gone) {
        return;
    }
    if (!lazy) {
        __atomic_add_fetch(&g_code_drop, chunk, __ATOMIC_RELAXED);
    }
    h->back.dropped += chunk;
    seen_put(h->seen, u, end, false); /* new code there needs a key again */
}

/* The shader code at [addr, addr + size) has its key. */
static void shader_seen(uint64_t addr, uint64_t size)
{
    bool lazy;
    if (g_seen_off || !size || !can_drop(addr, &lazy)) {
        return;
    }
    if (addr % SEEN_UNIT) {
        O2N_ERR("NVN: no more shader code memory is given back: the code at 0x%lx does not start "
                "at a multiple of 256 bytes",
                LU(addr));
        g_seen_off = true;
        return;
    }
    NvnPoolHost *h = code_pool(addr, size);
    if (!h) {
        return;
    }
    if (!h->seen) {
        const uint64_t units = (h->size + SEEN_UNIT - 1) / SEEN_UNIT;
        h->seen = calloc((units + 63) / 64, sizeof(*h->seen));
    }
    if (!h->seen) {
        return;
    }
    const uint64_t off = addr - (uint64_t)(uintptr_t)h->cpu;
    seen_put(h->seen, off / SEEN_UNIT, (off + size + SEEN_UNIT - 1) / SEEN_UNIT, true);
    const uint64_t chunk = lazy ? 1ull << g_o2n_commit.shift : O2N_GB_CHUNK;
    for (uint64_t c = addr & ~(chunk - 1); c < addr + size; c += chunk) {
        code_chunk_drop(h, c, chunk, lazy);
    }
}

/* --- levels textures leave out (texture_size, nvn.c tex_cut) ----------------
 *
 * Nobody reads the levels a texture leaves out, so after its image is made
 * their whole chunks are given back, data and all. Service thread. */
static uint64_t g_cut_tex, g_cut_bytes, g_cut_given;
static uint32_t g_cut_refused, g_cut_over;

/* Those levels are the lead bytes at off of the pool. */
static void cut_drop(uint32_t slot, NvnPoolHost *h, uint64_t off, uint64_t lead)
{
    const uint64_t a = (uint64_t)(uintptr_t)h->cpu + off;
    bool lazy;
    if (!lead || !can_drop(a, &lazy)) {
        return;
    }
    const uint64_t chunk = lazy ? 1ull << g_o2n_commit.shift : O2N_GB_CHUNK;
    const uint64_t hi = (a + lead) & ~(chunk - 1);
    uint64_t given = 0;
    for (uint64_t c = (a + chunk - 1) & ~(chunk - 1); c < hi;) {
        if (under_range(h, c, c + chunk)) {
            c += chunk;
        } else if (lazy) {
            if (o2n_commit_mapped(&g_o2n_commit, c) &&
                o2n_commit_drop(&g_o2n_commit, c, o2n_heap_unmap) == 0) {
                given += chunk;
            }
            c += chunk;
        } else {
            /* A whole run of free chunks in one call. */
            uint64_t end = c + chunk;
            while (end < hi && !under_range(h, end, end + chunk)) {
                end += chunk;
            }
            given += o2n_gb_drop(&g_o2n_gb, c, end - c, &k_gb_ops);
            c = end;
        }
    }
    const bool first = !h->back.cut_hi;
    h->back.cut_lo = first || off < h->back.cut_lo ? off : h->back.cut_lo;
    h->back.cut_hi = off + lead > h->back.cut_hi ? off + lead : h->back.cut_hi;
    h->back.dropped += given;
    __atomic_add_fetch(&g_cut_given, given, __ATOMIC_RELAXED);
    static uint32_t told;
    if (given && told < 4) {
        told++;
        O2N_INFO("NVN: memory pool %u: %lu KiB went back to the system from the levels that "
                 "texture_size leaves out of a texture; these span %lu KiB",
                 slot, LU(given >> 10), LU(lead >> 10));
    }
}

/* --- the block over a whole pool ------------------------------------------------- */

/* The pool is finalized: all the runtime has for it goes. */
static void pool_close(uint32_t slot, NvnPoolHost *h)
{
    early_settle(slot, false);
    o2n_nvn_gpu_span_drop(slot); /* first: other blocks can get its addresses next */
    (void)o2n_tex_keep_drop(&g_tex_keep, tex_kept_in_pool, &slot);
    /* The virtual pool's mappings, then what the runtime made over it. */
    o2n_nvn_vpool_destroy(slot);
    ranges_destroy(h);
    free(h->seen);
    h->seen = NULL;
    /* A game thread may name the shaders of a pool here again: after both. */
    __atomic_store_n(&h->prekeyed, 0, __ATOMIC_RELEASE);
    o2n_nvn_ximg_destroy(h->ximg);
    h->noimage = false;
    h->ximg = NULL;
    if (h->mb && h->state == 1) {
        g_nvn.pool_bytes -= h->size;
        o2n_nvn_gone_note(slot, h->gpu, h->size);
        dkMemBlockDestroy(h->mb);
    }
    if (__atomic_load_n(&h->back.at_start, __ATOMIC_ACQUIRE) != 0) {
        gb_take_pool(slot);
    }
    /* In this order: the hash is of the bytes as the game left them. */
    o2n_nvn_nocpu_pool_gone(slot);
    fin_keep(slot);
    h->mb = NULL;
    h->gpu = 0;
    __atomic_store_n(&h->state, 0, __ATOMIC_RELEASE);
}

/* Shader code never runs, so it needs no GPU memory, only an address to name
   shaders by. */
static void pool_open_code(uint32_t slot, NvnPoolHost *h)
{
    h->mb = NULL;
    h->gpu = NVN_SHADER_POOL_GPU(slot);
    o2n_nvn_gpu_span_add(slot, h->gpu, h->size, 0);
    O2N_INFO("NVN: memory pool %u is shader code, which never runs: it gets no GPU memory block, "
             "only the address 0x%lx, by which its shaders are named",
             slot, LU(h->gpu));
    __atomic_store_n(&h->state, 1, __ATOMIC_RELEASE);
}

/* Makes the block over pool slot; state 2 keeps a failure. */
static uint32_t pool_open(uint32_t slot, NvnPoolHost *h)
{
    const uint64_t cpu = (uint64_t)(uintptr_t)h->cpu;
    uint32_t rc = k_fail;
    if (!cpu || !h->size || ((cpu | h->size) & 0xFFF) || h->size > 0xFFFFF000ull) {
        O2N_ERR("NVN: no deko3d block could be made for memory pool %u (0x%lx bytes at 0x%lx, "
                "flags 0x%x)",
                slot, LU(h->size), LU(cpu), h->flags);
        goto failed;
    }
    if (early_settle(slot, true)) {
        return 0;
    }
    /* Lazy memory has to be mapped, the GPU cannot fault it in. Only if all
       of it fits: a map that failed half way would leave the process with
       nothing. */
    rc = gpu_commit(h, slot, cpu, h->size);
    if (rc) {
        goto failed;
    }
    const bool own = o2n_nvn_own_images();
    uint32_t flags;
    DkMemBlock mb = pool_memblock(slot, h, 0, h->size, &flags);
    h->noimage = mb && !(flags & DkMemBlockFlags_Image);
    if (!mb) {
        O2N_ERR("NVN: memory pool %u: deko3d made no block for all of it, 0x%lx bytes at 0x%lx",
                slot,
                LU(h->size), LU(cpu));
        rc = k_fail;
        goto failed;
    }
    if (h->noimage && !own) {
        O2N_ERR("NVN: the block over memory pool %u came without deko3d's mappings for images; the "
                "runtime makes its own for the textures there",
                slot);
    }
    pool_publish_block(slot, h, mb, flags);
    return 0;
failed:
    __atomic_store_n(&h->state, 2, __ATOMIC_RELEASE);
    return rc;
}

/* Makes what stands for all of pool slot, if it has not been tried yet: 0 or
   an error result. destroy: takes everything of the pool down again. */
static uint32_t pool_block(uint32_t slot, bool destroy)
{
    if (slot - 1u >= NVN_MAX_POOLS) {
        return k_fail;
    }
    NvnPoolHost *h = &g_nvn.pools[slot - 1];
    if (destroy) {
        pool_close(slot, h);
        return 0;
    }
    if (h->state) {
        return h->state == 1 ? 0 : k_fail;
    }
    if (h->flags & NVN_POOL_SHADER_CODE) {
        pool_open_code(slot, h);
        return 0;
    }
    if (make_device(g_nvn.origin, g_nvn.depth) != 0) {
        return k_fail;
    }
    return h->flags & NVN_POOL_VIRTUAL ? o2n_nvn_vpool_reserve(slot) : pool_open(slot, h);
}

/* mb is the block over the whole pool from now on. */
static void pool_publish_block(uint32_t slot, NvnPoolHost *h, DkMemBlock mb, uint32_t flags)
{
    pool_attr_check(slot, h->cpu, h->size, flags);
    g_nvn.pool_bytes += h->size;
    g_nvn.pools_made++;
    h->mb = mb;
    h->gpu = dkMemBlockGetGpuAddr(mb);
    o2n_nvn_gpu_span_add(slot, h->gpu, h->size, 0);
    __atomic_store_n(&h->state, 1, __ATOMIC_RELEASE); /* last: other threads read h now */
    O2N_INFO("NVN: memory pool %u is at GPU 0x%lx (0x%lx bytes, flags 0x%x); in all %lu MiB in "
             "memory blocks and %lu MiB of lazy memory mapped",
             slot, LU(h->gpu), LU(h->size), h->flags, LU(g_nvn.pool_bytes >> 20),
             LU(o2n_commit_bytes(&g_o2n_commit) >> 20));
}

/* --- textures ---------------------------------------------------------------------- */

/* --- diagnostics: discarded textures ------------------------------------------
 *
 * nvn_discard_pool: the textures of one pool that are not render targets are
 * not drawn, and their texels need no memory. */
static uint32_t g_discard_pool; /* its slot, 0: none */
static uint64_t g_discarded, g_discarded_bytes; /* textures left out, and their size */
static uint64_t g_discard_sweeps;

BOOT_OPTION(o2n_nvn_set_discard_pool, uint32_t, g_discard_pool)

/* Whether a partial block lies under the pool's window at offset off. */
static bool window_used(const NvnPoolHost *h, uint64_t off)
{
    const uint64_t w = off >> NVN_RANGE_SHIFT;
    return h->part.win && w < h->part.nwin && h->part.win[w];
}

/* A sweep after each DISCARD_EVERY such textures, if the process has less
   than DISCARD_FLOOR left: lazy memory of the pool outside GPU blocks goes
   (its render targets and descriptors have blocks). Service thread: blocks
   are made there too, so none is being made over a chunk that goes. */
#define DISCARD_EVERY 16
#define DISCARD_FLOOR (512ull << 20)
static void discard_sweep(NvnPoolHost *h)
{
    if (g_discarded % DISCARD_EVERY || !h->cpu) {
        return;
    }
    u64 limit = 0, in_use = 0;
    svcGetInfo(&in_use, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&limit, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    if (in_use + DISCARD_FLOOR < limit) {
        return;
    }
    const uint32_t shift = g_o2n_commit.shift;
    const uint64_t chunk = 1ull << shift, dropped_before = g_o2n_commit.dropped;
    const uint64_t cpu = (uint64_t)(uintptr_t)h->cpu, end = cpu + h->size;
    for (uint64_t c = (cpu + chunk - 1) & ~(chunk - 1); c + chunk <= end; c += chunk) {
        const bool idle = o2n_commit_mapped(&g_o2n_commit, c) && !window_used(h, c - cpu) &&
                          !window_used(h, c - cpu + chunk - 1);
        if (idle && o2n_commit_drop(&g_o2n_commit, c, o2n_heap_unmap) == 0) {
            h->back.dropped += chunk;
        }
    }
    if (g_discard_sweeps < 8) {
        g_discard_sweeps++;
        O2N_INFO("NVN: discard pool: a sweep gave %lu MiB back, with %lu of %lu MiB used and %lu "
                 "textures discarded so far",
                 LU((g_o2n_commit.dropped - dropped_before) << shift >> 20), LU(in_use >> 20),
                 LU(limit >> 20), LU(g_discarded));
    }
}

/* --- diagnostics: what textures hold ------------------------------------------ */

/* Textures alike in all of these are one kind. The table has the kinds with
   the most storage; `from` is where the game made the first of a kind, the
   call first and its callers behind it. The service thread writes it. The
   supervisor reads it for the census too, where a torn read only spoils a
   line. */
#define TOP_SHOWN 24 /* in a report */
typedef struct {
    int32_t w, h, d; /* the size of level 0 */
    int32_t levels;
    uint32_t format, flags, target, pool;
    uint32_t count;
    uint64_t bytes;
    uint64_t from[1 + NVN_TEX_CALLERS];
} TopKind;
static TopKind g_top[NVN_TOP_KINDS];
static uint32_t g_top_n, g_top_changes;

static uint32_t top_find(const NvnTex *t, uint32_t pool)
{
    uint32_t i = 0;
    for (const TopKind *k = g_top; i < g_top_n; i++, k++) {
        if (k->format == t->format && k->w == t->width && k->h == t->height &&
            k->d == t->depth && k->levels == t->levels && k->flags == t->flags &&
            k->target == t->target && k->pool == pool) {
            break;
        }
    }
    return i;
}

/* The place for a kind that is not in the table: a new one, or that of the
   smallest if this one has more bytes; else NVN_TOP_KINDS. */
static uint32_t top_place(uint64_t bytes)
{
    if (g_top_n < NVN_TOP_KINDS) {
        return g_top_n++;
    }
    uint32_t least = 0;
    for (uint32_t i = 1; i < g_top_n; i++) {
        if (g_top[i].bytes < g_top[least].bytes) {
            least = i;
        }
    }
    return g_top[least].bytes < bytes ? least : NVN_TOP_KINDS;
}

/* Counts the new texture t with its bytes of storage. Returns its kind + 1,
   0 if the table is full of larger ones. */
static uint32_t top_add(const NvnTex *t, uint64_t bytes, uint32_t pool, uint64_t lr,
                        const uint64_t *up)
{
    const uint32_t known = top_find(t, pool);
    if (known < g_top_n) {
        TopKind *const k = &g_top[known];
        k->bytes += bytes;
        k->count++;
        g_top_changes += bytes >= (1u << 20); /* smaller ones are no news */
        return known + 1;
    }
    const uint32_t at = top_place(bytes);
    if (at == NVN_TOP_KINDS) {
        return 0;
    }
    g_top_changes++;
    TopKind k = {.format = t->format, .w = t->width, .h = t->height, .d = t->depth,
                 .levels = t->levels, .target = t->target, .flags = t->flags, .pool = pool,
                 .bytes = bytes, .count = 1, .from = {lr}};
    if (up) {
        memcpy(&k.from[1], up, NVN_TEX_CALLERS * sizeof(*up));
    }
    g_top[at] = k;
    /* Nothing of the new kind in this place was freed yet. */
    __atomic_store_n(&g_nvn_top.freed_bytes[at], 0, __ATOMIC_RELAXED);
    __atomic_store_n(&g_nvn_top.freed[at], 0, __ATOMIC_RELAXED);
    __atomic_fetch_add(&g_nvn_top.gen[at], 1, __ATOMIC_RELAXED);
    return at + 1;
}

/* The game's callers of a kind's first texture: "a < b < c". */
static void top_from(const TopKind *k, char *s, size_t n)
{
    size_t at = 0;
    for (uint32_t i = 0; i <= NVN_TEX_CALLERS && at < n - 1; i++) {
        if (i) {
            if (!k->from[i]) {
                break;
            }
            at += (size_t)o2n_snprintf(s + at, n - at, " < ");
            at = at < n - 1 ? at : n - 1;
        }
        o2n_gate_describe(k->from[i], s + at, n - at);
        at += strlen(s + at);
    }
}

/* The TOP_SHOWN kinds that hold the most now, if any changed since. */
static void top_kinds_log(void)
{
    static uint32_t logged = ~0u;
    const uint32_t n = g_top_n;
    if (!n || logged == g_top_changes) {
        return;
    }
    logged = g_top_changes;
    struct {
        uint64_t made, live;
        uint32_t count, nlive;
        bool shown;
    } s[NVN_TOP_KINDS];
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t gone = RLX(g_nvn_top.freed[i]);
        const uint64_t gone_bytes = RLX(g_nvn_top.freed_bytes[i]);
        s[i].shown = false;
        s[i].count = g_top[i].count;
        s[i].made = g_top[i].bytes;
        s[i].nlive = s[i].count > gone ? s[i].count - gone : 0;
        s[i].live = s[i].made > gone_bytes ? s[i].made - gone_bytes : 0;
    }
    for (uint32_t rank = 1; rank <= n && rank <= TOP_SHOWN; rank++) {
        uint32_t m = n;
        for (uint32_t i = 0; i < n; i++) {
            if (!s[i].shown && (m == n || s[i].live > s[m].live ||
                                (s[i].live == s[m].live && s[i].made > s[m].made))) {
                m = i;
            }
        }
        s[m].shown = true;
        const TopKind *k = &g_top[m];
        char from[48 * (NVN_TEX_CALLERS + 1)];
        top_from(k, from, sizeof(from));
        O2N_INFO("memory: textures #%u: %u live of %u made, %dx%dx%d, %d level(s), format 0x%x, "
                 "flags 0x%x, target %u, pool %u: %lu MiB live, %lu MiB made (first made from %s)",
                 rank, s[m].nlive, s[m].count, k->w, k->h, k->d, k->levels, k->format, k->flags,
                 k->target, k->pool, LU(s[m].live >> 20), LU(s[m].made >> 20), from);
    }
}

/* The GPU driver's memory for this process (gfx_service.c), if it changed. */
static void nv_mem_log(void)
{
    static char told[96];
    char now[sizeof(told)];
    o2n_nv_status_text(now, sizeof(now));
    if (strcmp(now, told) == 0) {
        return;
    }
    memcpy(told, now, sizeof(told));
    if (!g_map_quick) {
        O2N_INFO("memory: the GPU driver has %s; %lu memory blocks were made for the GPU", now,
                 LU(g_nvn_blocks_made));
    } else {
        O2N_INFO("memory: the GPU driver has %s; %lu memory blocks were made for the GPU; "
                 "gpu_map_quick tried %u small maps without a wait, of which the kernel refused "
                 "%u, made after one",
                 now, LU(g_nvn_blocks_made), RLX(g_map_quick_n), RLX(g_map_quick_back));
    }
}

/* What the Texture size setting has done, if it did more since. */
static void cut_log(void)
{
    static uint64_t told;
    const uint64_t n = RLX(g_cut_tex);
    if (n == told) {
        return;
    }
    told = n;
    O2N_INFO("memory: texture_size: %lu textures are drawn at most %u pixels on a side; %lu MiB of "
             "larger levels are left out and %lu MiB of that given back; %u copies or targets of "
             "such levels were skipped, and %u textures lie over them",
             LU(n), o2n_nvn_texture_size(), LU(RLX(g_cut_bytes) >> 20),
             LU(RLX(g_cut_given) >> 20), RLX(g_cut_refused), g_cut_over);
}

static void top_log(void)
{
    gb_status();
    cut_log();
    nv_mem_log();
    top_kinds_log();
}

/* --- diagnostics: sizes of render targets and viewports ------------------------- */

/* Pairs of sizes, each to be logged once. True: this one is new, and there
   was room for it (max). */
typedef struct {
    uint32_t w0, h0, w1, h1;
} SizePair;
static bool size_pair_new(SizePair *list, uint32_t *n, uint32_t max, SizePair p)
{
    if (*n >= max) {
        return false;
    }
    for (const SizePair *s = list; s < list + *n; s++) {
        if (s->w0 == p.w0 && s->h0 == p.h0 && s->w1 == p.w1 && s->h1 == p.h1) {
            return false;
        }
    }
    list[(*n)++] = p;
    return true;
}

static inline uint32_t level_side(uint32_t side, uint32_t level)
{
    return side >> level ? side >> level : 1;
}

/* A size in texels. */
typedef struct {
    uint32_t w, h;
} Size2;

/* The size of the level a target is bound at; 0x0 for no texture. */
static void target_size(const RecTarget *t, uint32_t *w, uint32_t *h)
{
    const NvnTexHost *th = nvn_tex_host(t->tex);
    const uint32_t level = (t->view.set & NVN_VIEW_LEVELS) ? t->view.base_level : 0;
    const bool any = th && level < 16;
    *w = any ? level_side(th->width, level) : 0;
    *h = any ? level_side(th->height, level) : 0;
}

/* Targets of different sizes were bound together: colour 0 and colour
   `which`, or the depth target (-1). The GPU draws only where all of them
   are, so this shows a pass where a profile option (o2n/config.h) changed
   the size of only some. */
#define RT_MISMATCHES 8
static void rt_mismatch(uint32_t w0, uint32_t h0, uint32_t w, uint32_t h, int which)
{
    static SizePair seen[RT_MISMATCHES];
    static uint32_t n;
    if (!size_pair_new(seen, &n, RT_MISMATCHES, (SizePair){w0, h0, w, h})) {
        return;
    }
    char name[24] = "depth";
    if (which >= 0) {
        snprintf(name, sizeof(name), "colour %d", which);
    }
    O2N_INFO("NVN: the game bound render targets that differ in size: colour 0 is %ux%u, %s is "
             "%ux%u", w0,
             h0, name, w, h);
}

/* The bound targets' size, and whether they are colour with depth. */
static uint32_t g_rt_w, g_rt_h;
static bool g_rt_scene;

/* The size the scene is drawn at, for the frame pacing summary: a dynamic
   resolution goes on long after the pairs of vp_seen are full. In a frame it
   is the viewport most draws used, on targets with colour and depth 320 or
   wider: depth alone is a shadow map, which can be larger than the scene,
   and colour alone a post effect, the interface or a movie at the output
   size. The largest viewport would not do, as one pass over the whole target
   (occlusion blur, stencil fill) makes that the target's size in all frames;
   it only counts in a frame without draws. Service thread. */
#define VP_DRAW_SIZES 4
#define VP_SCENE_MIN_W 320
typedef struct {
    uint32_t w, h, draws;
} VpDraw;
static VpDraw g_vpd[VP_DRAW_SIZES]; /* this frame's */
typedef struct {
    uint32_t w, h;
} VpSize;
static VpSize g_vp_largest; /* of the viewports set in this frame */
static struct {
    VpSize min, max, last;
    uint32_t frames;
} g_vpw; /* over the frames of a summary */

static uint64_t vp_area(VpSize s)
{
    return (uint64_t)s.w * s.h;
}

/* For each draw. */
static void vp_scene_draw(const DkViewport *v)
{
    if (!g_rt_scene || g_rt_w < VP_SCENE_MIN_W || v->width < 1.0f || v->height < 1.0f) {
        return;
    }
    const uint32_t vw = (uint32_t)v->width, vh = (uint32_t)v->height;
    const uint32_t w = vw < g_rt_w ? vw : g_rt_w, h = vh < g_rt_h ? vh : g_rt_h;
    /* The entry of this size, or the first free one. */
    uint32_t i = 0;
    while (i < VP_DRAW_SIZES && g_vpd[i].draws && (g_vpd[i].w != w || g_vpd[i].h != h)) {
        i++;
    }
    VpDraw *const e = i < VP_DRAW_SIZES ? &g_vpd[i] : NULL;
    if (e) {
        e->draws++;
        e->h = h;
        e->w = w;
    }
}

/* At the end of a frame: its scene size goes into the summary. */
static void vp_scene_frame(void)
{
    /* Among equals the size that was drawn at first. */
    const VpDraw *top = g_vpd;
    for (const VpDraw *e = g_vpd + 1; e < g_vpd + VP_DRAW_SIZES; e++) {
        top = e->draws > top->draws ? e : top;
    }
    const VpSize scene = top->draws ? (VpSize){top->w, top->h} : g_vp_largest;
    memset(g_vpd, 0, sizeof(g_vpd));
    g_vp_largest = (VpSize){0, 0};
    if (!scene.w) {
        return; /* nothing of the scene in this frame */
    }
    const uint64_t area = vp_area(scene);
    if (!g_vpw.frames++ || area < vp_area(g_vpw.min)) {
        g_vpw.min = scene;
    }
    if (area > vp_area(g_vpw.max)) {
        g_vpw.max = scene;
    }
    g_vpw.last = scene;
}

/* A viewport was set. Each new pair of viewport and target size is logged:
   with render targets made smaller than the game asks, its viewports have to
   follow, or the picture is cut off. */
#define VP_PAIRS 24
static void vp_seen(uint32_t w, uint32_t h)
{
    static SizePair seen[VP_PAIRS];
    static uint32_t n;
    if (g_rt_scene && g_rt_w >= VP_SCENE_MIN_W) {
        const VpSize seen_part = {w > g_rt_w ? g_rt_w : w, h > g_rt_h ? g_rt_h : h};
        if (vp_area(seen_part) > vp_area(g_vp_largest)) {
            g_vp_largest = seen_part;
        }
    }
    if (g_rt_w && size_pair_new(seen, &n, VP_PAIRS, (SizePair){w, h, g_rt_w, g_rt_h})) {
        O2N_INFO("NVN: a viewport of %ux%u, a render target of %ux%u%s", w, h, g_rt_w, g_rt_h,
                 w == g_rt_w && h == g_rt_h ? "" : " (not the same size)");
    }
}

/* --- textures: nvnTextureInitialize ----------------------------------------------- */

/* Block b of the texture table, made if it is not there yet: outside the
   lock the caller holds, as only this thread makes them. NULL: no memory. */
static NvnTexHost *tex_block(uint32_t b)
{
    if (!g_nvn.tex[b]) {
        o2n_spin_unlock(&g_nvn.lock);
        NvnTexHost *const made = calloc(NVN_TEX_BLOCK, sizeof(*made));
        o2n_spin_lock(&g_nvn.lock);
        __atomic_store_n(&g_nvn.tex[b], made, __ATOMIC_RELEASE);
    }
    return g_nvn.tex[b];
}

/* A free texture slot, cleared and marked used; 0: none. */
static uint32_t tex_slot_take(void)
{
    static uint32_t gen;
    NvnTexHost *blk = NULL;
    o2n_spin_lock(&g_nvn.lock);
    uint32_t at = g_tex_low;
    for (; at < NVN_TEX_BLOCKS * NVN_TEX_BLOCK; at++) {
        blk = tex_block(at / NVN_TEX_BLOCK);
        if (!blk || !blk[at % NVN_TEX_BLOCK].used) {
            break;
        }
        blk = NULL;
    }
    if (blk) {
        gen = gen + 1 ? gen + 1 : 1; /* never 0 */
        blk[at % NVN_TEX_BLOCK] = (NvnTexHost){.used = 1, .gen = gen};
        g_tex_low = at + 1;
    }
    o2n_spin_unlock(&g_nvn.lock);
    return blk ? at + 1 : 0;
}

/* Bytes in a texel of a buffer texture; 0 for a format the replay cannot
   read from a buffer. */
static uint8_t texbuf_bpp(uint32_t format)
{
    const O2nNvnFormat *f = o2n_nvn_format(format);
    uint32_t bw = 1, bh = 1;
    const uint32_t b = f && f->image ? o2n_dk_format_block(f->image, &bw, &bh) : 0;
    return b <= 16 && bw == 1 && bh == 1 ? (uint8_t)b : 0;
}

/* Its array layers (faces of a cube, slices of a 3D texture). */
static uint32_t tex_layers(const NvnTex *t)
{
    bool partial = false;
    const uint32_t depth = o2n_nvn_dk_depth(t->target, t->depth, &partial);
    switch (t->target) {
    case NVN_TARGET_CUBEMAP:
        return 6;
    case NVN_TARGET_CUBEMAP_ARRAY:
        return depth * 6;
    case NVN_TARGET_1D_ARRAY:
    case NVN_TARGET_2D_ARRAY:
    case NVN_TARGET_2D_MULTISAMPLE_ARRAY:
    case NVN_TARGET_3D:
        return depth;
    default:
        return 1;
    }
}

/* What the replay has to know of the game's texture t, with or without an
   image. */
static void tex_describe(NvnTexHost *h, const NvnTex *t)
{
    const uint32_t made = t->levels > 0 ? (uint32_t)t->levels : 1;
    const uint32_t levels = made > t->cut ? made - t->cut : 1;
    const int samples = t->samples > 16 ? 16 : t->samples;
    h->format = t->format;
    h->target = (uint8_t)t->target;
    h->buffer = t->target == NVN_TARGET_BUFFER;
    h->tbuf_bpp = h->buffer ? texbuf_bpp(t->format) : 0;
    h->width = t->width > 0 ? (uint32_t)t->width : 1;
    h->height = t->height > 0 ? (uint32_t)t->height : 1;
    h->full_w = t->full_w;
    h->full_h = t->full_h;
    h->levels = (uint8_t)(levels > 255 ? 255 : levels);
    h->layers = tex_layers(t);
    h->samples = (uint8_t)(samples > 1 ? samples : 1);
    h->has_swizzle = t->has_swizzle;
    h->poff = t->off;
    const NvnPool *const pool = t->pool;
    h->pool = pool && pool->magic == NVN_POOL_MAGIC ? pool->slot : 0;
    memcpy(h->swizzle, t->swizzle, sizeof(h->swizzle));
    h->dsmode = t->dsmode;
}

/* A texture in the making. */
typedef struct {
    const NvnTex *t;
    NvnTexHost *h;
    NvnPoolHost *ph;
    const DkImageLayout *layout; /* of its image, without the levels left out */
    uint64_t size;               /* of the storage the game knows */
    uint64_t lead, isize;        /* the levels left out, and the image behind them */
    uint32_t slot;
    bool off_page;               /* a depth texture not on a 64 KiB page of its pool */
} TexNew;

/* Counts it in its pool's census. */
static void tex_census(const TexNew *n)
{
    NvnCensus *k = nvn_census(n->t->pool);
    const uint32_t side = n->h->width > n->h->height ? n->h->width : n->h->height;
    uint32_t cls = 0;
    while (cls + 1 < NVN_CENSUS_SIDES && (256u << cls) < side) {
        cls++;
    }
    k->tex++;
    k->tex_bytes += n->size;
    k->side_bytes[cls] += n->size;
    if (n->t->levels > 1) {
        k->tex_mipped_bytes += n->size;
    }
    if (n->t->flags & NVN_TEX_COMPRESSIBLE) {
        k->tex_compressible_bytes += n->size;
    }
    const uint64_t end = (uint64_t)n->t->off + n->size;
    if (n->t->off >= 0 && end > k->tex_high) {
        k->tex_high = end;
    }
}

/* nvn_discard_pool: whether it is one that is not drawn. */
static bool tex_discard(const TexNew *n)
{
    const NvnTex *t = n->t;
    if (n->h->pool != g_discard_pool ||
        (t->flags & (NVN_TEX_COMPRESSIBLE | NVN_TEX_DISPLAY | NVN_TEX_LINEAR_RENDER_TARGET))) {
        return false;
    }
    g_discarded_bytes += n->size;
    if (++g_discarded == 1) {
        O2N_INFO("NVN: nvn_discard_pool: pool %u's textures are not drawn unless they are render "
                 "targets; here is the first, %dx%d in format 0x%x",
                 n->h->pool, t->width, t->height, t->format);
    }
    discard_sweep(n->ph);
    return true;
}

/* Whether an image can start at its offset.
   deko3d gives a block's whole 64 KiB pages the kind a depth texture needs,
   so such a texture has to start on one, and the alignment nvn.c tells the
   game says so. But the game may align the texture's CPU address, which on
   a Switch 2 is the pool's GPU address too: in a pool that starts inside a
   64 KiB page the texture then starts inside a page of the block. The
   runtime's own image mappings take that, if the self-test at boot found it
   to work (g_nvn_tested.ximg_offpage): only in the depth mapping do the pages it
   lies in get its kind (nvn_vpool.c). Each kind of depth has a mapping of
   its own, so two kinds can share a page. */
static bool tex_offset_ok(TexNew *n, uint32_t align)
{
    const int64_t off = n->t->off;
    n->off_page = (off & (align - 1)) != 0;
    if (!n->off_page) {
        return true;
    }
    const uint8_t tested = __atomic_load_n(&g_nvn_tested.ximg_offpage, __ATOMIC_ACQUIRE);
    const char *why;
    if (align != O2N_VMAP_PAGE || (off & 0x1FF)) {
        why = "no image can start there";
    } else if (tested == 2) {
        why = "depth textures like this failed in the self-test at boot";
    } else if (!o2n_nvn_own_images()) {
        why = "this kind needs image mappings made by the runtime, which are turned off";
    } else if (tested != 1 && tested != 3) {
        why = "the self-test at boot had no depth texture like this";
    } else {
        return true;
    }
    ONCE("NVN: a texture not drawn: its place 0x%lx in the pool, for format 0x%x, should be a "
         "multiple of 0x%x (%s)",
         LU(off), n->t->format, align, why);
    return false;
}

/* The block a texture's image lies in. */
typedef struct {
    DkMemBlock mb;
    uint64_t lo, size, gpu; /* the pool offsets it is over, from its GPU address */
    struct NvnXImg **ximg;  /* the runtime's image mappings of it, NULL: it has deko3d's */
} TexHome;

/* The block over the whole pool if there is one, else a partial one over the
   image (made if needed; a shader code pool only has such). mb NULL: not
   possible. */
static TexHome tex_home(const TexNew *n)
{
    NvnPoolHost *ph = n->ph;
    early_settle(n->h->pool, !n->t->cut);
    if (ph->state == 1 && ph->mb) {
        return (TexHome){ph->mb, 0, ph->size, ph->gpu, ph->noimage ? &ph->ximg : NULL};
    }
    NvnRange *r = range_get(n->h->pool, (uint64_t)n->t->off + n->lead, n->isize);
    if (!r) {
        return (TexHome){0};
    }
    return (TexHome){r->mb, r->lo, r->hi - r->lo, r->gpu, r->image ? NULL : &r->ximg};
}

/* The image is made, at pitch address gpu. */
static void tex_made(const TexNew *n, NvnCall *c, uint64_t gpu)
{
    n->h->gpu = gpu;
    n->h->bytes = n->size;
    n->h->ibytes = n->isize;
    c->a[2] = gpu;
}

/* Nobody reads the levels it left out any more: their memory goes. */
static void tex_cut_done(const TexNew *n)
{
    if (!n->h->cut || !n->lead || __atomic_load_n(&g_nvn_tested.cut, __ATOMIC_ACQUIRE) == 3) {
        return;
    }
    __atomic_add_fetch(&g_cut_tex, 1, __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_cut_bytes, n->lead, __ATOMIC_RELAXED);
    cut_drop(n->h->pool, n->ph, (uint64_t)n->t->off, n->lead);
}

/* Logs where the image of a depth texture is, for a GPU fault on a write in a
   depth mapping. */
static void tex_depth_note(const TexNew *n, const TexHome *in)
{
    static uint32_t told;
    const NvnTexHost *h = n->h;
    const O2nNvnFormat *f = o2n_nvn_format(n->t->format);
    if (!f || !(f->flags & O2N_FMT_DEPTH) || told >= 1024) {
        return;
    }
    told++;
    O2N_INFO("NVN: depth texture %u (%ux%u format 0x%x) in memory pool %u at +0x%lx: "
             "image of 0x%lx bytes at 0x%lx, in the block over 0x%lx..0x%lx%s, submit "
             "%lu",
             n->slot, h->width, h->height, h->format, h->pool, LU(n->t->off), LU(n->isize),
             LU(tex_img_gpu(h)), LU(in->lo), LU(in->lo + in->size),
             n->off_page ? " (which is not the start of a 64 KiB page there)" : "",
             LU(submits_all()));
}

/* The image of a texture in a virtual pool. */
static void tex_image_virtual(const TexNew *n, NvnCall *c)
{
    NvnTexHost *h = n->h;
    if (n->off_page) {
        ONCE("NVN: a depth texture not drawn: depth needs whole 64 KiB pages, and it lies at 0x%lx "
             "in virtual memory pool %u",
             LU(n->t->off), h->pool);
        return;
    }
    const uint64_t at = (uint64_t)n->t->off + n->lead;
    const uint32_t errors = g_dk_errors;
    h->ok = o2n_nvn_vtex(&h->img, n->layout, h->pool, at) && g_dk_errors == errors;
    if (!h->ok) {
        ONCE("NVN: a texture not drawn: there is no image for it in virtual memory pool %u, offset "
             "0x%lx",
             h->pool, LU(n->t->off));
        return;
    }
    tex_made(n, c, n->ph->gpu + at);
}

/* The image of any other. */
static void tex_image(const TexNew *n, NvnCall *c)
{
    NvnTexHost *h = n->h;
    const uint64_t off = (uint64_t)n->t->off;
    const TexHome in = tex_home(n);
    if (!in.mb) {
        ONCE("NVN: no GPU block lies under the storage of a texture (pool %u, flags 0x%x, offset "
             "0x%lx, 0x%lx bytes), so it cannot be drawn",
             h->pool, n->ph->flags, LU(off), LU(n->size));
        return;
    }
    const uint64_t at = off + n->lead - in.lo;
    if (!in.ximg) {
        if (n->off_page) {
            ONCE("NVN: a depth texture not drawn: it lies at 0x%lx in its pool, within a 64 KiB "
                 "page, and in the mappings deko3d made for images there depth needs a whole one",
                 LU(off));
            return;
        }
        const uint32_t errors = g_dk_errors;
        dkImageInitialize(&h->img, n->layout, in.mb, (uint32_t)at);
        h->ok = g_dk_errors == errors;
        tex_made(n, c, in.gpu + at);
        if (h->ok) {
            tex_cut_done(n);
        }
        return;
    }
    if (!*in.ximg) {
        *in.ximg = o2n_nvn_ximg_create(h->pool, in.mb, n->ph->cpu + in.lo, in.size, n->ph->flags);
    }
    const uint32_t errors = g_dk_errors;
    h->ok = *in.ximg && o2n_nvn_ximg_tex(&h->img, n->layout, h->pool, *in.ximg, in.gpu, at) &&
            g_dk_errors == errors;
    if (!h->ok) {
        ONCE("NVN: a texture not drawn: there is no image for it in memory pool %u, offset 0x%lx",
             h->pool, LU(off));
        return;
    }
    tex_made(n, c, in.gpu + at);
    tex_cut_done(n);
    tex_depth_note(n, &in);
}

/* p[0] the game's texture, p[1] and a[3] its callers; out: a[0] the slot,
   a[1] the size of the storage, a[2] its GPU address. One without an image
   is no error: the game goes on, and what uses it is not drawn. */
static uint32_t tex_init(NvnCall *c)
{
    const NvnTex *t = c->p[0];
    if (make_device(g_nvn.origin, g_nvn.depth) != 0) {
        return k_fail;
    }
    const uint32_t slot = tex_slot_take();
    if (!slot) {
        ONCE("NVN: texture table full");
        return k_fail;
    }
    NvnTexHost *h = nvn_tex_host(slot);
    tex_describe(h, t);
    g_nvn.textures++;
    c->a[0] = slot;
    c->a[1] = 0;
    DkImageLayout whole, rest;
    if (!o2n_nvn_layout(t, &whole)) {
        ONCE("NVN: deko3d has no image for texture format 0x%x (target %u); draws go without "
             "textures of that kind",
             t->format, t->target);
        return 0;
    }
    const uint64_t size = dkImageLayoutGetSize(&whole);
    c->a[1] = size;
    c->a[2] = 0;
    TexNew n = {.t = t, .h = h, .layout = &whole, .size = size, .isize = size, .slot = slot};
    if (t->cut) {
        /* Without its first levels (texture_size). The game still has the
           whole size, and the image is the end of that. */
        if (!o2n_nvn_layout_cut(t, &rest) || dkImageLayoutGetSize(&rest) >= size) {
            ONCE("NVN: no image could be made for a texture that texture_size cut down; draws go "
                 "without it");
            return 0;
        }
        n.layout = &rest;
        n.isize = dkImageLayoutGetSize(&rest);
        n.lead = size - n.isize;
        h->cut = t->cut;
        h->width = level_side(h->width, t->cut);
        h->height = level_side(h->height, t->cut);
    }
    if (!h->pool) {
        ONCE("NVN: a texture came without a memory pool; draws go without it");
        return 0;
    }
    n.ph = &g_nvn.pools[h->pool - 1];
    const uint32_t kind = top_add(t, size, h->pool, c->a[3], c->p[1]);
    h->top_kind = (uint16_t)kind;
    h->top_gen = kind ? (uint16_t)RLX(g_nvn_top.gen[kind - 1]) : 0;
    tex_census(&n);
    if (tex_discard(&n)) {
        return 0;
    }
    if (t->off < 0 || (uint64_t)t->off + size > n.ph->size) {
        ONCE("NVN: a texture reaches past its pool's end: offset 0x%lx, size 0x%lx, pool of 0x%lx "
             "bytes",
             LU(t->off), LU(size), LU(n.ph->size));
        return 0;
    }
    if (!tex_offset_ok(&n, dkImageLayoutGetAlignment(&whole))) {
        return 0;
    }
    if (!t->cut && n.ph->back.cut_hi && (uint64_t)t->off < n.ph->back.cut_hi &&
        (uint64_t)t->off + size > n.ph->back.cut_lo && g_cut_over++ < 4) {
        O2N_INFO("NVN: in memory pool %u (+ 0x%lx) a texture of %ux%u, format 0x%x, was put where "
                 "texture_size had cut levels off another one: that part of it is all zero",
                 h->pool, LU(t->off), h->width, h->height, h->format);
    }
    if (!n.ph->state && (n.ph->flags & NVN_POOL_VIRTUAL)) {
        pool_block(h->pool, false); /* for its address range */
    }
    if (n.ph->virt.pool) {
        tex_image_virtual(&n, c);
    } else {
        tex_image(&n, c);
    }
    return 0;
}

/* --- samplers ---------------------------------------------------------------------- */

static float g_max_aniso; /* gpu_max_anisotropy; 0: as the game asks */

void o2n_nvn_set_max_anisotropy(uint32_t max)
{
    g_max_aniso = (float)max;
}

/* Counts what the game asked for: 1, 2, 4, 8, and 16 or more. */
static void aniso_note(float a)
{
    static uint32_t by[5], all;
    uint32_t k = 0;
    while (k < 4 && a >= (float)(2u << k)) {
        k++;
    }
    all++;
    if (++by[k] == 1 || !(all & (all - 1))) {
        O2N_INFO("NVN: after %u samplers, how many the game wanted with which anisotropic filter: "
                 "1x %u, 2x %u, 4x %u, 8x %u, 16x %u%s",
                 all, by[0], by[1], by[2], by[3], by[4],
                 g_max_aniso > 0.0f ? " (capped by gpu_max_anisotropy)" : "");
    }
}

/* Logs each different sampler state, up to SAMPLER_LOG of them: wrong
   filtering or wrapping on the screen starts here. */
enum { SAMPLER_LOG = 48 };
static void sampler_note(const NvnSamplerParams *p)
{
    static uint32_t n;
    static NvnSamplerParams seen[SAMPLER_LOG];
    uint32_t i = 0;
    while (i < n && memcmp(&seen[i], p, sizeof(*p))) {
        i++;
    }
    if (i < n || n == SAMPLER_LOG) {
        return;
    }
    seen[n++] = *p;
    uint32_t border[4];
    _Static_assert(sizeof(border) == sizeof(p->border), "words of a border colour");
    memcpy(border, p->border, sizeof(border));
    O2N_INFO("NVN: sampler state %u: filter min %u mag %u, wrap %u %u %u, compare mode %u func %u, "
             "reduction %u; times 100: lod %d..%d, bias %d; anisotropy %d; border %08x %08x %08x "
             "%08x",
             n, p->min_filter, p->mag_filter, p->wrap_s, p->wrap_t, p->wrap_r, p->compare_mode,
             p->compare_func, p->reduction, (int)(p->lod_min * 100.0f),
             (int)(p->lod_max * 100.0f), (int)(p->lod_bias * 100.0f), (int)p->aniso, border[0],
             border[1], border[2], border[3]);
}

/* deko3d's wrap modes and filters by NVN's numbers. */
static DkWrapMode sampler_wrap(uint32_t nvn)
{
    static const uint8_t k_dk[8] = {
        DkWrapMode_Clamp,
        DkWrapMode_Repeat,
        DkWrapMode_MirrorClamp,
        DkWrapMode_MirrorClampToEdge,
        DkWrapMode_MirrorClampToBorder,
        DkWrapMode_ClampToBorder,
        DkWrapMode_MirroredRepeat,
        DkWrapMode_ClampToEdge,
    };
    return (DkWrapMode)k_dk[nvn % 8];
}

/* The filters go nearest, linear for each of: no levels, the nearest level,
   between two. Past the last is as the last. */
static void sampler_min_filter(DkSampler *s, uint32_t nvn)
{
    static const uint8_t k_mip[3] = {DkMipFilter_None, DkMipFilter_Nearest, DkMipFilter_Linear};
    nvn = nvn < 5 ? nvn : 5;
    s->minFilter = nvn % 2 ? DkFilter_Linear : DkFilter_Nearest;
    s->mipFilter = (DkMipFilter)k_mip[nvn / 2];
}

/* The anisotropy the game asked for, under gpu_max_anisotropy. */
static float sampler_aniso(float asked)
{
    const float a = asked < 1.0f ? 1.0f : asked;
    aniso_note(a);
    return g_max_aniso > 0.0f && a > g_max_aniso ? g_max_aniso : a;
}

/* p[0] the game's sampler, out[0] its descriptor. */
static uint32_t sampler_desc(NvnCall *c)
{
    const NvnSamplerParams *const p = c->p[0];
    DkSampler s;
    sampler_note(p);
    dkSamplerDefaults(&s);
    sampler_min_filter(&s, (uint32_t)p->min_filter);
    s.magFilter = p->mag_filter ? DkFilter_Linear : DkFilter_Nearest;
    const uint32_t wrap[3] = {p->wrap_s, p->wrap_t, p->wrap_r};
    for (uint32_t i = 0; i < 3; i++) {
        s.wrapMode[i] = sampler_wrap(wrap[i]);
    }
    s.maxAnisotropy = sampler_aniso(p->aniso);
    s.lodBias = p->lod_bias;
    s.lodClampMax = p->lod_max;
    s.lodClampMin = p->lod_min;
    s.compareEnable = p->compare_mode != 0;
    /* The same numbers, 1 to 8. */
    s.compareOp = p->compare_func - 1u < 8u ? (DkCompareOp)p->compare_func : DkCompareOp_Less;
    s.reductionMode = (DkSamplerReduction)(p->reduction > 2 ? 0 : p->reduction);
    /* The words as they are: floats, or integers from the i and ui setters. */
    _Static_assert(sizeof(s.borderColor) == sizeof(p->border), "words of a border colour");
    memcpy(s.borderColor, p->border, sizeof(s.borderColor));
    dkSamplerDescriptorInitialize((DkSamplerDescriptor *)c->out[0], &s);
    return 0;
}

/* --- queues and replay ---------------------------------------------------------------- */

/* Ticks the service thread waited: in dkQueueAcquireImage (present), for
   command memory the GPU still reads (any submit; the part of it in
   presents), and in dkQueuePresentImage. */
static uint64_t g_acquire_ticks, g_ringwait_ticks, g_pring_ticks, g_qpresent_ticks;
static uint64_t g_ring_taken; /* command ring slices handed to deko3d, every queue */
static uint32_t g_sc_nimg;    /* how many swapchain images the last presented window has */

/* gpu_swapchain_images (o2n/config.h); 0: one for each texture of the window. */
static uint32_t g_sc_images;

void o2n_nvn_set_swapchain_images(uint32_t n)
{
    bool valid = n >= 2 && n <= NVN_SC_IMAGES_MAX;
    g_sc_images = valid ? n : 0;
}

/* A queue's command memory is a ring of slices. How far the replay can run
   ahead of the GPU depends on its size, not on the game's frame pacing: too
   small, and the GPU has only a few milliseconds of work left after a
   present and idles until the game's next submit. So the first queue, which
   the game draws on, has 16 MiB. The rest only see copies and fences and
   make do with 4 MiB (36 MiB saved over all queues). When a ring is full
   the replay waits until the GPU is past its oldest slice, which the frame
   pacing summary shows as "other submits waited"; it also shows the command
   memory a frame takes. */
#define RING_SLICE (256u << 10)
#define RING_SLICES 64
#define RING_SLICES_SMALL 16

/* A GPU block one queue uses for itself and enlarges on demand. Commands on
   their way to the GPU may still name the blocks it had before, so those
   stay until queue_fini. */
#define QB_OLD 8
typedef struct {
    DkMemBlock mem; /* the one in use, NULL: none yet */
    uint32_t size;
    uint32_t nold;  /* those before it, in old[] */
    DkMemBlock old[QB_OLD];
} QueueBlock;

/* What deko3d's counter report writes: the counter, then the GPU's time. */
typedef struct {
    uint64_t value, ts;
} ProgSlot;
#define PROG_N 256u /* list reports a queue has room for */

/* An image of one colour. */
typedef struct {
    uint32_t format, width, height; /* format: deko3d's */
    uint32_t rgba[4];
} ClearFill;

/* The newest use of a ring slice: the list it was in, and which end marks
   of that list came after everything in the slice. */
typedef struct {
    uint32_t seq;
    bool reported; /* the list's progress report */
    bool fenced;   /* the slice's fence */
} SliceUse;

typedef struct {
    DkMemBlock ring, c0;       /* command memory; graphics bank 0 (c0_stage) */
    uint32_t nslices, slice;   /* slices in the ring; the next one to hand out */
    uint32_t ntouched;         /* slices the open list has, in touched[] */
    uint32_t touched[RING_SLICES];
    bool armed[RING_SLICES];   /* the GPU may still read the slice */
    DkFence fence[RING_SLICES];
    SliceUse use[RING_SLICES];
    DkFence finish;
    /* Progress of the queue's lists. A list's number is seq when it ends
       (ring_submit); it then writes a timestamp report to entry number %
       PROG_N of prog, CPU uncached. The report passes through the GPU's L2
       and may sit there until deko3d's flush after the next submission
       (postSubmitFlush), so the last list of a queue that goes quiet can
       look unfinished although it is done. */
    DkMemBlock prog;
    volatile ProgSlot *prog_cpu; /* the CPU's view of it; NULL: no reports */
    DkGpuAddr prog_gpu;
    uint32_t seq;              /* lists ended so far */
    uint8_t prog_ok[PROG_N];   /* the entry belongs to a list that reports */
    uint64_t list_rec[PROG_N]; /* the list's last record: brackets a GPU fault */
    /* The fence behind the last slice of the newest list, for ring_dry: a
       fence's semaphore is in memory no cache holds (deko3d), so unlike the
       report it shows at once that the GPU ran dry. last_fence_seq is that
       list's number + 1, 0 when the list wrote no slice. */
    DkFence last_fence;
    uint32_t last_fence_seq;
    uint32_t ev_list; /* number + 1 of the newest list that waits for an event */
    bool sent;        /* the queue got work after gpu_serialize's last wait for it */
    /* Blocks for copies that need a detour: the 2D image clear_slices
       clears and copies into a 3D texture's slices, copy_slices' buffer
       between two 3D slices, and the 2D images for the source and
       destination slice of a blit. */
    QueueBlock clr, stg, bsrc, bdst;
    /* clear_slices: all texels of its image are this colour. The same clear
       for another slice needs only the copy. */
    bool clr_filled;
    ClearFill clr_fill;
} QueueRing;

static QueueRing g_rings[NVN_MAX_QUEUES];

/* A new block of size bytes for b. The old one is kept: lists that use it may
   still run. */
static bool queue_block_grow(QueueBlock *b, uint64_t size, const char *what)
{
    if (b->mem && b->nold >= QB_OLD) {
        ONCE("NVN: %s: no larger block for the queue any more, after %u of them", what,
             QB_OLD);
        return false;
    }
    if (size > UINT32_MAX) {
        return false; /* more than a deko3d block can have */
    }
    const DkMemBlockMaker maker =
        block_maker((uint32_t)size, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached |
                                        DkMemBlockFlags_Image);
    const DkMemBlock mem = memblock_create(&maker);
    if (!mem) {
        ONCE("NVN: %s: could not allocate %lu KiB", what, LU(size >> 10));
        return false;
    }
    if (b->mem) {
        b->old[b->nold++] = b->mem;
    }
    b->mem = mem;
    b->size = (uint32_t)size;
    return true;
}

/* Makes sure b has need bytes, rounded up to 64 KiB, usable for images too.
   What was in a smaller block does not move over. False when that is not
   possible. */
static bool queue_block(QueueBlock *b, uint64_t need, const char *what)
{
    const uint64_t step = 64u << 10, size = (need + step - 1) & ~(step - 1);
    return size <= b->size || queue_block_grow(b, size, what);
}

static void queue_block_free(QueueBlock *b)
{
    while (b->nold) {
        dkMemBlockDestroy(b->old[--b->nold]);
    }
    if (b->mem) {
        dkMemBlockDestroy(b->mem);
    }
    *b = (QueueBlock){0};
}

/* Questions about the GPU's progress answered by a report alone, and those
   that took a fence. */
static uint64_t g_prog_skipped, g_prog_waited;

/* Whether the GPU is past the end of list seq: 1 yes, 0 no, -1 when memory
   does not tell (the list wrote no report, or a later list has its entry)
   and only a fence can. Worth asking first: even a wait on a fence long
   passed is a call into the GPU driver. The report is taken at the crop
   unit, so it lands after all work ahead of it. */
static int list_passed(const QueueRing *r, uint32_t seq)
{
    const uint32_t k = seq % PROG_N;
    const uint32_t back = r->seq - seq; /* 1 for the newest ended list */
    if (r->prog_cpu && back - 1 < PROG_N && r->prog_ok[k]) {
        return r->prog_cpu[k].ts != 0;
    }
    return -1;
}

/* Whether the GPU may still have to get past the queue's newest event wait.
   gpu_serialize must not wait for such a queue: the signal may be in a list
   of another queue that the service thread has yet to send. Looking only at
   the last list would miss an empty one sent after the waiting one. "Does
   not tell" counts as ahead, but not once PROG_N lists went out since. */
static bool ev_wait_ahead(const QueueRing *r)
{
    if (!r->ev_list) {
        return false;
    }
    const uint32_t waiting = r->ev_list - 1;
    return r->seq - waiting <= PROG_N && list_passed(r, waiting) != 1;
}

/* Waits until the GPU no longer reads slice s of q's ring. */
static void slice_wait(NvnQueueHost *q, QueueRing *r, uint32_t s)
{
    const SliceUse *u = &r->use[s];
    if (u->reported && list_passed(r, u->seq) == 1) {
        g_prog_skipped++;
        return;
    }
    const uint64_t start = armGetSystemTick();
    if (u->fenced) {
        dkFenceWait(&r->fence[s], -1);
    } else {
        /* The slice was taken for its list's report, after the last fence.
           Rare: the ring has to come round before the GPU ends that list. */
        dkQueueWaitIdle(q->q);
    }
    g_ringwait_ticks += armGetSystemTick() - start;
    g_prog_waited++;
}

/* Gives q's command buffer the next slice of its ring. */
static void ring_take(NvnQueueHost *q, QueueRing *r)
{
    const uint32_t s = r->slice;
    if (r->ntouched >= r->nslices) {
        /* replay_rec starts a new list at half a ring, long before this. */
        O2N_ERR("NVN: the command ring is full with one command list alone");
    }
    if (r->armed[s]) {
        slice_wait(q, r, s);
        r->armed[s] = false;
    }
    if (r->ntouched < r->nslices) {
        r->touched[r->ntouched] = s;
        r->ntouched++;
    }
    g_ring_taken++;
    dkCmdBufAddMemory(q->cb, r->ring, s * RING_SLICE, RING_SLICE);
    r->slice = s + 1 < r->nslices ? s + 1 : 0;
}

/* The open list has used up its slice (DkCmdBufMaker.cbAddMem): it goes on in
   the next one. */
static void cb_add_mem(void *user, DkCmdBuf cb, size_t min)
{
    NvnQueueHost *const q = user; /* cb is q->cb */
    (void)cb;
    if (min > RING_SLICE) {
        O2N_ERR("NVN: a slice of the command ring is too small for the 0x%lx bytes deko3d wants",
                LU(min));
    }
    ring_take(q, &g_rings[queue_index(q)]);
}

/* Notes that a game queue got work (list, fence, wait, present), for
   gpu_serialize. */
static void queue_sent(DkQueue dq)
{
    for (uint32_t i = 0; i < NVN_MAX_QUEUES; i++) {
        g_rings[i].sent |= g_nvn.queues[i].q == dq;
    }
}

/* Sends the fences and waits a queue holds back. Not on a failed queue,
   where deko3d reports the flush itself as an error. */
static void queue_flush(DkQueue dq)
{
    if (dkQueueIsInErrorState(dq)) {
        return;
    }
    dkQueueFlush(dq);
    queue_sent(dq);
}

/* Opens a new list on q. */
static void ring_begin(NvnQueueHost *q)
{
    QueueRing *r = &g_rings[queue_index(q)];
    r->ntouched = 0;
    dkCmdBufClear(q->cb);
    ring_take(q, r); /* memory for the first commands */
}

static void ts_poll(void);
static void ts_submitted(const NvnQueueHost *q, DkFence *f, uint32_t seq, bool prog);
static void compute_wait(NvnQueueHost *q);

/* gpu_serialize (o2n_nvn_set_serialize): finds out whether a hang depends on
   the replay getting ahead of the GPU, by making the service thread wait:
     1  when a list has been sent;
     2  when a queued call other than queue work comes up and lists were sent
        after the previous wait (serialize_wait);
     3  when a list is about to go out, for the other queues, so that the GPU
        has work of one queue at a time;
     4  the same, but where the other queue has sent nothing new, it is given
        a fence without a wait: the GPU still changes queues, and the replay
        does not stop;
     5  when a list is about to go out, for its own queue, so that the GPU
        has one list of each queue at a time. */
static uint32_t g_serialize;
static bool g_serialize_sent;
/* Its waits, [1] on queues that got work since the one before and [0] on
   the others: ticks and count. Then the queues it passed over. */
static uint64_t g_ser_ticks[2], g_ser_waits[2], g_ser_skips;
/* Mode 4's fence of each idle queue. The next is sent once the GPU is past
   it. */
static bool g_ser_kicked[NVN_MAX_QUEUES];
static DkFence g_ser_kick[NVN_MAX_QUEUES];

BOOT_OPTION(o2n_nvn_set_serialize, uint32_t, g_serialize)

/* gpu_zcull (o2n_nvn_set_zcull): which game queues get a zcull context: 0
   all, 1 the first, 2 none. In deko3d each has its own context over one
   shared zcull region, which the GPU saves and restores whenever it changes
   queues (one waits for an event of another). */
static uint32_t g_zcull;

BOOT_OPTION(o2n_nvn_set_zcull, uint32_t, g_zcull)

/* gpu_target_barrier: O2N_TARGET_BARRIER_*, whether it is on at all, the
   barriers it added and how many of them the last summary had. */
static uint32_t g_target_barrier_mode;
static bool g_target_barrier = true;
static uint64_t g_tb_added, g_tb_logged;

void o2n_nvn_set_target_barrier(uint32_t mode)
{
    g_target_barrier = mode != O2N_TARGET_BARRIER_OFF;
    g_target_barrier_mode = mode;
}

/* gpu_l2_wait (o2n_nvn_set_l2_wait): where a SetReference goes before
   deko3d's L2 flush. Bit 1: flushes in a list (the game's barriers and ours);
   bit 2: at the end of lists and at fences sent alone. The Switch 1 driver
   has SetReference ahead of its L2 flush and none at a queue flush; deko3d
   has none ahead of it and one behind every flush. DkBarrier_Full is the
   barrier that puts one first. */
static uint32_t g_l2_wait;

BOOT_OPTION(o2n_nvn_set_l2_wait, uint32_t, g_l2_wait)

/* gpu_serialize 4, for a queue that got no work since its last wait: a fence
   with a cache flush, but no wait for it. False: the one before is still on
   its way, and does. */
static bool serialize_kick(uint32_t i, DkQueue dq)
{
    DkFence *const kick = &g_ser_kick[i];
    if (g_ser_kicked[i] && dkFenceWait(kick, 0) != DkResult_Success) {
        return false;
    }
    g_ser_kicked[i] = true;
    dkQueueSignalFence(dq, kick, true);
    dkQueueFlush(dq);
    return true;
}

/* gpu_serialize's wait for one game queue. Each is a fence with a cache
   flush, a driver call and the wait itself, and queues that got no work
   since the last one need it too: without it the GPU hang can come back. */
static void serialize_idle(uint32_t i)
{
    QueueRing *const r = &g_rings[i];
    const DkQueue dq = g_nvn.queues[i].q;
    if (!dq) {
        return;
    }
    bool waits = !ev_wait_ahead(r) && !dkQueueIsInErrorState(dq);
    if (waits) {
        const uint64_t begun = armGetSystemTick();
        const uint32_t kind = r->sent ? 1 : 0;
        if (kind == 0 && g_serialize == 4) {
            waits = serialize_kick(i, dq);
        } else {
            dkQueueWaitIdle(dq);
        }
        if (waits) {
            r->sent = false;
            g_ser_ticks[kind] += armGetSystemTick() - begun;
            g_ser_waits[kind]++;
        }
    }
    g_ser_skips += !waits;
}

static void serialize_wait(void)
{
    uint32_t i = 0;
    do {
        serialize_idle(i);
    } while (++i < NVN_MAX_QUEUES);
    g_serialize_sent = false;
}

/* Lists given to the GPU: the ticks that took (deko3d's submit and flush
   may wait for its own fences) and their number. NC_SUBMIT's share in the
   frame trace. */
static uint64_t g_handoff_ticks, g_handoff_n;

/* Fences for the slices of the open list from the i-th on; signalling one
   can itself take another slice, which then gets one too. Returns how many
   slices have one. */
static uint32_t slices_fence(NvnQueueHost *q, QueueRing *r, uint32_t i)
{
    for (; i < r->ntouched; i++) {
        const uint32_t s = r->touched[i];
        dkCmdBufSignalFence(q->cb, &r->fence[s], false);
        r->use[s].fenced = true;
        r->armed[s] = true;
    }
    return i;
}

/* Clears the open list's progress entry for its report. Not when the list
   that had it before has not reported yet: that report may still come. */
static bool report_open(QueueRing *r)
{
    const uint32_t k = r->seq % PROG_N;
    r->prog_ok[k] = 0;
    if (!r->prog_cpu || (r->seq >= PROG_N && !r->prog_cpu[k].ts)) {
        return false;
    }
    volatile ProgSlot *const slot = &r->prog_cpu[k];
    slot->value = 0;
    slot->ts = 0;
    /* The CPU's zeros have to be there before the GPU's report. */
    __asm__ volatile("dsb st" ::: "memory");
    r->prog_ok[k] = 1;
    return true;
}

/* Marks the queue if deko3d has it in its error state, which it never leaves.
   The first of all queues is logged. */
static void queue_error_check(NvnQueueHost *q)
{
    if (!q->in_error) {
        if (!dkQueueIsInErrorState(q->q)) {
            return;
        }
        __atomic_store_n(&q->in_error, 1, __ATOMIC_RELEASE);
    }
    ONCE("NVN: a GPU fault put deko3d queue %u into its error state, seen at submit %lu; by "
         "then: %lu draws, %u deko3d errors",
         queue_index(q) + 1, LU(q->submits), LU(q->draws), g_dk_errors);
}

/* Fences for the parts of the compute constant ring the open list wrote:
   cs_part_wait waits for them. */
static void cs_parts_fence(NvnQueueHost *q)
{
    const uint32_t qi = queue_index(q);
    for (uint32_t part = 0; part < C0_RING_PARTS; part++) {
        if (g_cs_state[part][qi] & 1) {
            g_cs_state[part][qi] = 2;
            dkCmdBufSignalFence(q->cb, &g_cs_fence[part][qi], false);
        }
    }
}

/* Ends q's open list. The order at its end matters: the waits for its work,
   the fences of what the list used (they free it for reuse), and last the
   progress report, which covers all of that. *last: the newest slice fence in
   it, or NULL. */
static DkCmdList list_end(NvnQueueHost *q, QueueRing *r, DkFence **last)
{
    const uint32_t number = r->seq, entry = number % PROG_N;
    const bool reports = report_open(r);
    /* gpu_l2_wait: the SetReference for deko3d's flush after the submit.
       Ahead of the fences, as it can take a slice. */
    if (g_l2_wait & 2) {
        dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
    }
    compute_wait(q); /* running jobs still read what the fences free */
    uint32_t fenced = slices_fence(q, r, 0);
    cs_parts_fence(q);
    fenced = slices_fence(q, r, fenced); /* a slice those fences took */
    *last = NULL;
    if (fenced) {
        *last = &r->fence[r->touched[fenced - 1]];
        ts_submitted(q, *last, number, reports);
    }
    if (reports) {
        dkCmdBufReportCounter(q->cb, DkCounter_Timestamp, r->prog_gpu + entry * sizeof(ProgSlot));
    }
    /* Slices the report took have no fence behind them. */
    for (uint32_t i = fenced; i < r->ntouched; i++) {
        const uint32_t s = r->touched[i];
        r->armed[s] = true;
        r->use[s].fenced = false;
    }
    for (uint32_t i = 0; i < r->ntouched; i++) {
        SliceUse *const u = &r->use[r->touched[i]];
        u->reported = reports;
        u->seq = number;
    }
    r->list_rec[entry] = q->records;
    r->seq = number + 1;
    return dkCmdBufFinishList(q->cb);
}

/* gpu_serialize's waits ahead of a list of queue qi (modes 3 to 5). */
static void serialize_before(uint32_t qi)
{
    const bool others = g_serialize == 3 || g_serialize == 4;
    const bool own = g_serialize == 5 && g_rings[qi].sent;
    for (uint32_t i = 0; i < NVN_MAX_QUEUES; i++) {
        if (i == qi ? own : others) {
            serialize_idle(i);
        }
    }
}

/* Ends q's open list and sends it. */
static void ring_submit(NvnQueueHost *q)
{
    const uint32_t qi = queue_index(q);
    QueueRing *const r = &g_rings[qi];
    DkFence *last;
    ts_poll();
    const DkCmdList list = list_end(q, r, &last);
    gpu_error_poll(q, g_ring_rec_lo[qi]);
    g_ring_rec_lo[qi] = q->records;
    serialize_before(qi);
    const uint64_t start = armGetSystemTick();
    dkQueueSubmitCommands(q->q, list);
    dkQueueFlush(q->q);
    /* Only now: deko3d fills in a list's fences as it submits the list
       (Queue::signalFence). Before, this was still the slice's last fence,
       passed long ago. */
    if (last) {
        r->last_fence = *last;
    }
    r->last_fence_seq = last ? r->seq : 0;
    g_handoff_ticks += armGetSystemTick() - start;
    g_handoff_n++;
    r->sent = g_serialize_sent = true;
    q->submits++;
    /* Bit 0: a wait went into this list. Bit 1: into the one just sent. */
    q->ev_wait = q->ev_wait & 1 ? 2 : 0;
    r->ev_list = q->ev_wait ? r->seq : r->ev_list;
    if (g_serialize == 1 && !ev_wait_ahead(r) && !dkQueueIsInErrorState(q->q)) {
        dkQueueWaitIdle(q->q);
    }
    queue_error_check(q);
}

/* gpu_l2_wait bit 2 for a fence or finish sent outside a list: an empty
   list first, whose end has the SetReference ahead of deko3d's L2 flush. */
static void l2_wait_list(NvnQueueHost *q)
{
    const bool wanted = (g_l2_wait & 2) && q->q;
    if (wanted && !dkQueueIsInErrorState(q->q)) {
        ring_begin(q); /* nothing is recorded */
        ring_submit(q);
    }
}

/* --- report timestamps in nanoseconds (gpu_timestamps) -----------------------------
 *
 * A counter report the game asks for goes from the GPU straight into the
 * game's memory: 64 bits of counter, then 64 bits of time. On Switch 1 that
 * time counts ticks (614.4 a microsecond), but an NVN 2 title reads
 * nanoseconds; one that turns it into seconds to steer its dynamic
 * resolution would see 0.61 of the GPU time it really used. So the service
 * thread remembers where each report goes and rewrites its time word once
 * the submit that wrote it is over. It checks at every submit and present,
 * oldest report first: a game that reads right away still finds ticks, one
 * that reads a frame later finds nanoseconds. Only the two timestamp
 * counters are rewritten; the time word of any other report stays in ticks.
 *
 * Sample counts (the game's occlusion queries) are remembered in every mode
 * but never changed. After their submit the value is read back from where
 * the game reads it, for the frame pacing summary (sc_done): a wrong count
 * steers what the game draws and no picture shows it.
 *
 * All of it on the service thread. */
#define TS_PENDING 256u

/* The NVNcounterType values that matter here. */
enum { TS_TYPE_TIMESTAMP = 0, TS_TYPE_SAMPLES = 1, TS_TYPE_TIMESTAMP_TOP = 16 };

/* A report on its way. */
typedef struct {
    uint64_t gpu;    /* where it goes; 0: dealt with */
    DkFence *fence;  /* passed after its submit; NULL while the list is open */
    uint64_t old_ts; /* a sample count's time word before the GPU's write */
    uint32_t queue, seq; /* the list it is in, for list_passed */
    uint32_t gen;    /* g_shown_gen when it was recorded */
    bool prog;       /* that list writes a progress report */
    bool ns, count;  /* to be rewritten; a sample count */
    bool old_ok;     /* old_ts could be read */
} TsPending;

/* Entries tail to head - 1, oldest first; the indices wrap at 32 bits. */
static TsPending g_ts[TS_PENDING];
static uint32_t g_ts_head, g_ts_tail;
static uint32_t g_ts_mode; /* O2N_TS_* */
static uint64_t g_ts_done, g_ts_lost, g_ts_nocpu;
static uint32_t g_shown_gen; /* presents so far */

/* Sample counts read since the last frame pacing summary, and the last
   SC_LAST of them with the present count they were recorded at. */
#define SC_LAST 24u
static struct {
    uint64_t n, zero;      /* counts read, and those that were 0 */
    uint64_t min, max;
    uint64_t same_ts;      /* time word unchanged: the GPU's write is not visible */
    uint64_t nocpu, lost;  /* no CPU address; pushed out of the ring */
    uint32_t lag_max;      /* most presents between recording and reading one */
    uint32_t nlast;        /* counts ever put into last[] */
    uint64_t last[SC_LAST];
    uint32_t last_gen[SC_LAST];
} g_sc;

/* For any thread: the mode is set once at boot. */
uint32_t o2n_nvn_ts_mode(void)
{
    return g_ts_mode;
}

BOOT_OPTION(o2n_nvn_set_timestamps, uint32_t, g_ts_mode)

static bool fence_passed(DkFence *f);

/* A pool in use whose memory the CPU can reach. */
static inline bool pool_cpu_readable(const NvnPoolHost *h)
{
    return h->used && h->cpu && !(h->flags & (NVN_POOL_CPU_NO_ACCESS | NVN_POOL_VIRTUAL));
}

/* Where the CPU has n bytes at gpu if one partial block of pool h holds them
   all; else NULL. */
static uint8_t *pool_part_cpu(const NvnPoolHost *h, uint64_t gpu, uint64_t n)
{
    for (const NvnRange *r = h->part.list; r; r = r->next) {
        const uint64_t at = gpu - r->gpu, len = r->hi - r->lo;
        if (gpu >= r->gpu && at + n <= len) {
            return h->cpu + r->lo + at;
        }
    }
    return NULL;
}

/* Where the CPU finds the n bytes at gpu, NULL if it cannot: looks through
   each pool's whole block and partial blocks. */
static uint8_t *ts_cpu(uint64_t gpu, uint64_t n)
{
    const uint32_t top = nvn_pools_top();
    uint8_t *cpu = NULL;
    for (uint32_t i = 0; i < top && !cpu; i++) {
        const NvnPoolHost *h = &g_nvn.pools[i];
        if (!pool_cpu_readable(h)) {
            continue;
        }
        const bool whole = __atomic_load_n(&h->state, __ATOMIC_ACQUIRE) == 1;
        cpu = whole && gpu >= h->gpu && gpu - h->gpu + n <= h->size ? h->cpu + (gpu - h->gpu)
                                                                    : pool_part_cpu(h, gpu, n);
    }
    return cpu;
}

/* GPU addresses lo to hi, memory of the game's that the CPU has at cpu. */
typedef struct {
    uint64_t lo, hi; /* hi: behind the last */
    const uint8_t *cpu;
} GpuCpuSpan;

/* Asks the index of GPU blocks, which stays quick with thousands of pools,
   for the block that holds the size bytes at gpu: 1 if it is *o, of pool *in,
   0 if there is none with memory the CPU has, -1 if the index does not know
   and only a walk through the pools can tell. */
static inline int block_indexed(uint64_t gpu, uint64_t size, GpuCpuSpan *o, const NvnPoolHost **in)
{
    O2nSpan at;
    const int known = o2n_spanset_find_span(&g_nvn_gpu_spans, gpu, &at);
    if (known != 1) {
        return known ? -1 : 0;
    }
    if (at.aux == SPAN_OFF_NONE) {
        return -1;
    }
    if (at.tag - 1u >= NVN_MAX_POOLS || at.hi - gpu < size) {
        return 0;
    }
    const NvnPoolHost *h = &g_nvn.pools[at.tag - 1];
    const uint64_t start = (uint64_t)at.aux << 12, len = at.hi - at.lo;
    if (!h->used || !h->cpu || start > h->size || h->size - start < len) {
        return 0;
    }
    *o = (GpuCpuSpan){at.lo, at.hi, h->cpu + start};
    *in = h;
    return 1;
}

/* ts_cpu for the 16 bytes of a sample count, without its walk if possible. */
static const uint8_t *sc_cpu(uint64_t gpu)
{
    GpuCpuSpan block;
    const NvnPoolHost *h;
    switch (block_indexed(gpu, 16, &block, &h)) {
    case 0:
        return NULL;
    case 1:
        return pool_cpu_readable(h) ? block.cpu + (gpu - block.lo) : NULL;
    default:
        return ts_cpu(gpu, 16);
    }
}

/* Notes a report of an NVN counter type that q's open list writes to gpu. */
static void ts_note(const NvnQueueHost *q, uint64_t gpu, uint32_t type)
{
    const bool count = type == TS_TYPE_SAMPLES;
    const bool ns = (type == TS_TYPE_TIMESTAMP || type == TS_TYPE_TIMESTAMP_TOP) &&
                    g_ts_mode == O2N_TS_NS;
    if (!gpu || !(ns || count)) {
        return;
    }
    if (g_ts_head - g_ts_tail >= TS_PENDING) {
        if (!ns) {
            /* Wanted for the summary only: not worth a timestamp that still
               has to be rewritten. */
            g_sc.lost++;
            return;
        }
        /* A queue is stuck. Its oldest report goes: a time stays in ticks, a
           count is never read. */
        const TsPending *old = &g_ts[g_ts_tail++ % TS_PENDING];
        if (old->gpu) {
            g_ts_lost += old->ns;
            g_sc.lost += old->count;
        }
    }
    TsPending *e = &g_ts[g_ts_head++ % TS_PENDING];
    *e = (TsPending){.gpu = gpu, .queue = queue_index(q), .gen = g_shown_gen, .ns = ns,
                     .count = count};
    /* The GPU's report will bring a later time than what is there now. */
    const uint8_t *now = count ? sc_cpu(gpu) : NULL;
    if (now) {
        memcpy(&e->old_ts, now + 8, sizeof(e->old_ts));
        e->old_ok = true;
    }
}

/* Reads a sample count whose submit is over. Without a cache flush, on
   purpose: this is the value a game thread gets. */
static void sc_done(const TsPending *e)
{
    const uint8_t *at = sc_cpu(e->gpu);
    if (!at) {
        g_sc.nocpu++;
        return;
    }
    uint64_t rep[2]; /* the count, the time */
    memcpy(rep, at, sizeof(rep));
    if (!g_sc.n++) {
        g_sc.min = g_sc.max = rep[0];
    } else if (rep[0] < g_sc.min) {
        g_sc.min = rep[0];
    } else if (rep[0] > g_sc.max) {
        g_sc.max = rep[0];
    }
    if (!rep[0]) {
        g_sc.zero++;
    }
    if (e->old_ok && rep[1] == e->old_ts) {
        g_sc.same_ts++;
    }
    const uint32_t lag = g_shown_gen - e->gen;
    if (lag > g_sc.lag_max) {
        g_sc.lag_max = lag;
    }
    const uint32_t k = g_sc.nlast++ % SC_LAST;
    g_sc.last[k] = rep[0];
    g_sc.last_gen[k] = e->gen;
}

/* q's open list ends as number seq, with f behind it, and with a progress
   report if prog: the reports noted in it can now be asked after. */
static void ts_submitted(const NvnQueueHost *q, DkFence *f, uint32_t seq, bool prog)
{
    const uint32_t qi = queue_index(q);
    for (uint32_t i = g_ts_tail; i != g_ts_head; i++) {
        TsPending *e = &g_ts[i % TS_PENDING];
        if (!e->gpu || e->fence || e->queue != qi) {
            continue;
        }
        e->fence = f;
        e->seq = seq;
        e->prog = prog;
    }
}

/* Whether the GPU is past the list of e, a submitted report. */
static bool ts_done(const TsPending *e)
{
    const int passed = e->prog ? list_passed(&g_rings[e->queue], e->seq) : -1;
    if (passed < 0) {
        g_prog_waited++;
        return fence_passed(e->fence);
    }
    g_prog_skipped++;
    return passed;
}

/* Whether a report after entry i (whose list is over) went to the same
   place and is there already. Then the memory holds the later one's time,
   and it alone may rewrite it, or it would be converted twice. */
static bool ts_overwritten(uint32_t i)
{
    const TsPending *e = &g_ts[i % TS_PENDING];
    while (++i != g_ts_head) {
        const TsPending *later = &g_ts[i % TS_PENDING];
        if (later->gpu != e->gpu || !later->fence) {
            continue;
        }
        const bool same_list = later->queue == e->queue && later->seq == e->seq;
        if (same_list || ts_done(later)) {
            return true;
        }
    }
    return false;
}

/* Rewrites the time word at gpu from ticks to nanoseconds. */
static void ts_convert(uint64_t gpu)
{
    uint8_t *at = ts_cpu(gpu, 8);
    if (!at) {
        g_ts_nocpu++;
        return;
    }
    /* The GPU wrote behind the CPU's cache: the first flush drops a stale
       line, the second puts the result in memory for a reader that
       invalidates its cache. */
    uint64_t t;
    armDCacheFlush(at, sizeof(t));
    memcpy(&t, at, sizeof(t));
    t = o2n_gpu_ticks_to_ns(t);
    memcpy(at, &t, sizeof(t));
    armDCacheFlush(at, sizeof(t));
    g_ts_done++;
}

/* The list of entry i is over: what its report left in memory is used. */
static void ts_take(uint32_t i)
{
    const TsPending *e = &g_ts[i % TS_PENDING];
    if (ts_overwritten(i)) {
        return;
    }
    if (e->count) {
        sc_done(e);
    }
    if (e->ns) {
        ts_convert(e->gpu + 8);
    }
}

/* Deals with every noted report whose list is over. A queue's reports arrive
   in their order: past its first open one that is not there yet, the queue
   is not asked about again. */
static void ts_poll(void)
{
    uint32_t waiting = 0; /* a bit for each such queue */
    for (uint32_t i = g_ts_tail; i != g_ts_head; i++) {
        TsPending *e = &g_ts[i % TS_PENDING];
        const uint32_t queue = 1u << e->queue;
        if (e->gpu && !(waiting & queue)) {
            if (e->fence && ts_done(e)) {
                ts_take(i);
                e->gpu = 0;
            } else {
                waiting |= queue;
            }
        }
        /* The tail goes along while all before it are dealt with. */
        g_ts_tail += i == g_ts_tail && !e->gpu;
    }
}

/* A block of at least size bytes for one queue; flags 0: deko3d's default. */
static DkMemBlock queue_mem(uint32_t size, uint32_t flags)
{
    const DkMemBlockMaker maker = block_maker(
        size, flags ? flags : DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    return memblock_create(&maker);
}

/* Frees what queue_init made besides the queue, which has to be gone, or was
   never made: the GPU may read none of it any more. */
static void queue_parts_free(NvnQueueHost *q, QueueRing *r)
{
    if (q->cb) {
        dkCmdBufDestroy(q->cb);
        q->cb = NULL;
    }
    block_free(&r->ring);
    block_free(&r->c0);
    q->rs.own.gpu = 0;
    /* The run watchdog reads the reports from its own thread: it must not
       find them once their block goes. */
    __atomic_store_n(&r->prog_cpu, NULL, __ATOMIC_RELEASE);
    block_free(&r->prog);
}

/* The state a deko3d queue starts with, where it is not all zero. */
static void replay_state_defaults(NvnReplayState *rs)
{
    dkRasterizerStateDefaults(&rs->rast.state);
    const uint32_t straight = DkSwizzle_PositiveX | DkSwizzle_PositiveY << 8 |
                              DkSwizzle_PositiveZ << 16 | (uint32_t)DkSwizzle_PositiveW << 24;
    for (uint32_t i = 0; i < 16; i++) {
        rs->view.port[i].far = 1.0f;
        rs->view.swizzle[i] = straight;
        rs->view.scissor[i] = (DkScissor){.width = 0xFFFF, .height = 0xFFFF};
    }
    memset(rs->depth.stencil_mask, 0xFF, sizeof(rs->depth.stencil_mask));
    memset(rs->depth.stencil_vmask, 0xFF, sizeof(rs->depth.stencil_vmask));
}

/* The block a queue's progress reports go to, all of them still to come. */
static void queue_reports_make(QueueRing *r, uint32_t slot)
{
    const uint32_t size = PROG_N * sizeof(ProgSlot);
    r->prog = queue_mem(size, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    if (!r->prog) {
        O2N_ERR("NVN: deko3d queue %u cannot report which list it finished (no memory): its "
                "command slices are freed by a fence each",
                slot);
        return;
    }
    r->prog_gpu = dkMemBlockGetGpuAddr(r->prog);
    r->prog_cpu = memset(dkMemBlockGetCpuAddr(r->prog), 0, size);
}

/* Banks 0 and 2 of the graphics stages: words nobody sets read 0. */
static void queue_banks_make(NvnReplayState *rs, const QueueRing *r, uint32_t slot)
{
    if (!r->c0) {
        O2N_ERR("NVN: deko3d queue %u has no block for the constant banks 0 and 2 of its graphics "
                "shaders; those that read them read nothing",
                slot);
        return;
    }
    memset(dkMemBlockGetCpuAddr(r->c0), 0, C0_GFX_BLOCK);
    rs->own.gpu = dkMemBlockGetGpuAddr(r->c0);
}

/* The game draws on the first queue it opens: that one gets the big ring,
   command memory and scratch while it is there. */
static bool queue_main_taken(void)
{
    const NvnQueueHost *q = g_nvn.queues, *const end = q + NVN_MAX_QUEUES;
    while (q < end && !(q->q && q->main)) {
        q++;
    }
    return q < end;
}

/* flags are the game's: deko3d's queues all do graphics, compute and copies.
   The slot is free, so it has no queue open. */
static uint32_t queue_init(uint32_t slot, uint32_t flags)
{
    (void)flags;
    if (make_device(g_nvn.origin, g_nvn.depth)) {
        return k_fail;
    }
    NvnQueueHost *const q = &g_nvn.queues[slot - 1];
    QueueRing *const r = &g_rings[slot - 1];
    q->q = NULL;
    q->cb = NULL;
    q->in_error = 0;
    memset(r, 0, sizeof(*r));
    memset(&q->rs, 0, sizeof(q->rs));
    const bool small = queue_main_taken();
    r->nslices = small ? RING_SLICES_SMALL : RING_SLICES;
    r->ring = queue_mem(r->nslices * RING_SLICE, 0);
    r->c0 = queue_mem(C0_GFX_BLOCK, 0);
    queue_reports_make(r, slot);
    queue_banks_make(&q->rs, r, slot);

    DkQueueMaker want;
    dkQueueMakerDefaults(&want, g_nvn.dev);
    want.perWarpScratchMemorySize = small ? SMALL_SCRATCH_PER_WARP : g_queue_scratch;
    want.commandMemorySize = small ? SMALL_QUEUE_CMDMEM : QUEUE_CMDMEM;
    want.flushThreshold = want.commandMemorySize; /* why: at QUEUE_CMDMEM */
    const bool no_zcull = g_zcull == 2 || (g_zcull == 1 && small);
    want.flags |= no_zcull ? DkQueueFlags_DisableZcull : 0;
    if (r->ring) {
        DkCmdBufMaker recorder;
        dkCmdBufMakerDefaults(&recorder, g_nvn.dev);
        recorder.cbAddMem = cb_add_mem;
        recorder.userData = q;
        q->cb = dkCmdBufCreate(&recorder);
    }
    if (q->cb) {
        q->q = dkQueueCreate(&want);
    }
    if (!q->q) {
        q->main = false;
        q->scratch = 0;
        O2N_ERR("NVN: deko3d did not make queue %u", slot);
        queue_parts_free(q, r);
        return k_fail;
    }
    q->main = !small;
    q->scratch = want.perWarpScratchMemorySize;
    replay_state_defaults(&q->rs);
    const uint32_t warps = (g_gpu_sms ? g_gpu_sms : 2) * (g_gpu_warps ? g_gpu_warps : 128);
    O2N_INFO("NVN: deko3d queue %u: scratch 0x%x per warp (%lu KiB), command ring %u KiB%s%s", slot,
             q->scratch, LU((uint64_t)q->scratch * warps >> 10), r->nslices * (RING_SLICE >> 10),
             small ? ", enough on the first queue for any shader" : "",
             no_zcull ? "; no zcull (gpu_zcull)" : "");
    return 0;
}

static uint32_t queue_fini(uint32_t slot)
{
    const uint32_t qi = slot - 1;
    NvnQueueHost *const q = &g_nvn.queues[qi];
    QueueRing *const r = &g_rings[qi];
    if (q->q) {
        dkQueueWaitIdle(q->q);
        /* Submits look for an error too, but not behind the very last one. */
        if (dkQueueIsInErrorState(q->q)) {
            O2N_ERR("NVN: the GPU channel of queue %u has failed; the queue is closed after %lu "
                    "submits",
                    slot, LU(q->submits));
        }
        dkQueueDestroy(q->q);
        q->q = NULL;
    }
    /* From here on the GPU reads none of its memory. */
    queue_parts_free(q, r);
    queue_block_free(&r->clr);
    queue_block_free(&r->stg);
    queue_block_free(&r->bsrc);
    queue_block_free(&r->bdst);
    r->clr_filled = false;
    for (uint32_t part = 0; part < C0_RING_PARTS; part++) {
        g_cs_state[part][qi] = 0;
    }
    q->scratch = 0;
    q->main = false;
    O2N_INFO("NVN: queue %u is closed after %lu submits with %lu records and %lu draws; %lu draws "
             "were skipped",
             slot, LU(q->submits), LU(q->records), LU(q->draws), LU(q->skipped_draws));
    __atomic_store_n(&q->used, 0, __ATOMIC_RELEASE); /* last: the slot can be taken now */
    return 0;
}

static void dd_kept(uint32_t slot, const NvnTexHost *h);

static uint32_t view_level(const NvnView *v)
{
    return (v->set & NVN_VIEW_LEVELS) ? v->base_level : 0;
}

/* Whether a view of a format has the memory layout of the image's own: as
   many bytes in blocks as large. Formats we do not know pass. */
static bool view_format_fits(uint32_t image, uint32_t view, char *why, size_t n)
{
    const O2nNvnFormat *fi = o2n_nvn_format(image), *fv = o2n_nvn_format(view);
    uint32_t iw = 1, ih = 1, vw = 1, vh = 1;
    const uint32_t ib = fi && fi->image ? o2n_dk_format_block(fi->image, &iw, &ih) : 0;
    const uint32_t vb = fv && fv->image ? o2n_dk_format_block(fv->image, &vw, &vh) : 0;
    if (!ib || !vb || (ib == vb && iw == vw && ih == vh)) {
        return true;
    }
    snprintf(why, n, "format 0x%x (%u bytes a %ux%u block, the image's %u a %ux%u)", view, vb, vw,
             vh, ib, iw, ih);
    return false;
}

/* What of a view is not inside the image of texture slot h, in why; true if
   something is. */
static bool view_outside(const NvnTexHost *h, const NvnView *view, char *why, size_t n)
{
    if ((view->set & NVN_VIEW_FORMAT) && !view_format_fits(h->format, view->format, why, n)) {
        return true;
    }
    /* The image starts at the game's level h->cut (texture_size). */
    if ((view->set & NVN_VIEW_LEVELS) && h->levels && view->base_level >= h->cut + h->levels) {
        snprintf(why, n, "level %u, past the %u the image has from its level %u up",
                 view->base_level, h->levels, h->cut);
        return true;
    }
    if ((view->set & NVN_VIEW_LAYERS) && h->layers && view->min_layer >= h->layers) {
        snprintf(why, n, "layer %u, past the %u of the image", view->min_layer, h->layers);
        return true;
    }
    return false;
}

/* Whether a target, clear or copy through view stays inside the image of
   texture slot h. deko3d checks views only in its debug build (dk_image.cpp
   ImageInfo::fromImageView). In the release build a format with more bytes
   a block makes the target wider in memory, and a level or layer that does
   not exist starts behind the image: the GPU writes over other textures or
   faults on unmapped space. Too many layers are no reason to refuse;
   target_view cuts them. */
static bool view_fits(uint32_t slot, const NvnTexHost *h, const NvnView *view)
{
    static uint32_t told;
    char why[96];
    if (!view_outside(h, view, why, sizeof(why))) {
        return true;
    }
    if (told < 16) {
        told++;
        O2N_ERR("NVN: texture %u (%ux%u format 0x%x, pool %u +0x%lx): a render target, clear or "
                "copy asks for a view with %s. deko3d would address memory past the image, so "
                "this is skipped",
                slot, h->width, h->height, h->format, h->pool, LU(h->poff), why);
    }
    return false;
}

/* texture_size left the target's level out of the image. */
static void target_cut_note(const RecTarget *t, const NvnTexHost *h)
{
    if (__atomic_fetch_add(&g_cut_refused, 1, __ATOMIC_RELAXED) < 4) {
        O2N_INFO("NVN: skipped: a copy or target use of level %u of texture %u, of which "
                 "texture_size keeps the levels from %u on",
                 view_level(&t->view), t->tex, h->cut);
    }
}

/* The game has finalized the target's texture. A few are told, which is
   enough: the self-test makes one at each start. */
static void target_kept_note(const RecTarget *t, const NvnTexHost *h)
{
    static uint32_t told;
    dd_kept(t->tex, h);
    if (told < 3) {
        told++;
        O2N_INFO("NVN: the game finalized render target texture %u (%ux%u, NVN format 0x%x) "
                 "before an earlier recorded command with it ran. Such commands still get its "
                 "image, as on the console, where a command holds the texture's address",
                 t->tex, h->width, h->height, h->format);
    }
}

/* The deko3d view of a render target or of one side of a copy or clear.
   False: there is nothing to draw into or copy, and the work is skipped. */
static bool target_view(const RecTarget *t, DkImageView *v)
{
    const NvnTexHost *const h = t->tex ? nvn_tex_host(t->tex) : NULL;
    if (!h || !h->ok) {
        return false;
    }
    if (view_level(&t->view) < h->cut) {
        target_cut_note(t, h);
        return false;
    }
    if (h->fini) {
        target_kept_note(t, h);
    }
    const NvnView *const asked = t->view.set ? &t->view : NULL;
    if (asked && !view_fits(t->tex, h, asked)) {
        return false;
    }
    if (!o2n_nvn_view(t->tex, asked, v)) {
        return false;
    }
    if (h->target == NVN_TARGET_3D) {
        /* Always the whole volume, typed as 3D. deko3d's release build takes
           a layer offset on a 3D target as whole volumes to skip (its debug
           build refuses one) and targets all slices anyway; typed as
           anything else, a step of one layer is again a whole volume. Clears
           per slice would land far behind the texture. The callers choose
           the slices: clear_texture by layer, copies by the region's z
           (view_slice). Registered textures and images do not come through
           here: a descriptor's address does not move with the layer of a 3D
           image. */
        v->type = DkImageType_None;
        v->layerOffset = v->layerCount = 0;
        return true;
    }
    const uint32_t end = v->layerOffset + (uint32_t)v->layerCount;
    if (v->layerCount && h->layers && end > h->layers) {
        v->layerCount = (uint16_t)(h->layers - v->layerOffset);
    }
    return true;
}

/* Logs and one-time work reached from the replay's per-draw code: kept out
   of line, away from the code every draw runs. */
#define SELDOM __attribute__((cold, noinline))

/* The first shader bindings with nothing behind them are logged, 8 of each
   kind. */
static uint32_t g_unbound_cbuf, g_unbound_sbuf;

/* For the frame pacing summary: bind calls, vertex attribute and stream
   states sent, and those not sent because the GPU had them. */
static uint64_t g_bc_calls;
static uint64_t g_vs_sent, g_vs_repeats;

/* Adds key to the list seen of *n keys (cap at most). False: it was there,
   or the list is full. */
static bool key_note(uint64_t *seen, uint32_t *n, uint32_t cap, uint64_t key)
{
    for (uint32_t i = 0; i < *n; i++) {
        if (seen[i] == key) {
            return false;
        }
    }
    if (*n >= cap) {
        return false;
    }
    seen[(*n)++] = key;
    return true;
}

/* --- work after compute jobs that no barrier waited for ---------------------
 *
 * NVN wants an order-primitives barrier between a dispatch and a draw that
 * needs its result. In deko3d that is a wait for idle of the 3D engine,
 * which waits for compute jobs too; its fragments and tiles barriers do not,
 * nor do cache invalidations alone. Whether the Switch 2 (driver or GPU)
 * orders a draw without the barrier is not known, so the runtime adds none:
 * it counts these draws for the frame pacing summary and names the shaders.
 *
 * A stretch of compute work (NvnQueueHost.compute) runs from a queue's first
 * dispatch to the next waiting barrier or draw. */
enum { CO_NONE, CO_CACHES, CO_FRAGMENTS }; /* the barriers since: k_co_gap */
static const char *const k_co_gap[] = {"no barrier", "cache invalidations only",
                                       "only an order-fragments or tiles barrier"};
static uint64_t g_co_open[3]; /* stretches a draw ended, by those barriers */
static uint64_t g_co_waited;  /* stretches a waiting barrier ended */
static uint64_t g_co_cs;      /* dispatches into an open stretch: they may overlap */
#define CO_KEYS 16u
static uint64_t g_co_key[CO_KEYS], g_co_cskey[CO_KEYS]; /* logged: before a draw, a dispatch */
static uint32_t g_co_nkey, g_co_ncskey;

static uint64_t fp_stage_key(const NvnQueueHost *q, uint32_t st);

static uint32_t compute_gap(const NvnQueueHost *q)
{
    if (!q->compute.bits) {
        return CO_NONE;
    }
    const uint32_t frag = NVN_BARRIER_ORDER_FRAGMENTS | NVN_BARRIER_ORDER_FRAGMENTS_TILED;
    return q->compute.bits & frag ? CO_FRAGMENTS : CO_CACHES;
}

/* q dispatches compute shader key: part of the open stretch, or a new one. */
static void compute_open(NvnQueueHost *q, uint64_t key)
{
    if (!q->compute.open) {
        q->compute.bits = q->compute.nkeys = 0;
    }
    q->compute.open = true;
    uint32_t n = q->compute.nkeys;
    if (key_note(q->compute.keys, &n, sizeof(q->compute.keys) / sizeof(q->compute.keys[0]), key)) {
        q->compute.nkeys = (uint8_t)n;
    }
}

/* q draws: ends an open stretch. Each of its shaders is logged once. */
static void compute_order(NvnQueueHost *q)
{
    if (!q->compute.open) {
        return;
    }
    q->compute.open = false; /* compute_gap reads the bits only */
    const uint32_t gap = compute_gap(q);
    g_co_open[gap]++;
    for (uint32_t j = 0; j < q->compute.nkeys; j++) {
        const uint64_t key = q->compute.keys[j];
        if (key_note(g_co_key, &g_co_nkey, CO_KEYS, key)) {
            O2N_INFO_LONG("NVN: queue %u: compute shader %016lx is followed by a draw (vertex "
                          "shader %016lx) with %s in between; it is number %u of the %u shaders "
                          "since the last barrier that waited for compute work (line %u of at "
                          "most %u about such shaders)",
                          queue_index(q) + 1, LU(key), LU(fp_stage_key(q, DkStage_Vertex)),
                          k_co_gap[gap], j + 1, (unsigned)q->compute.nkeys, g_co_nkey, CO_KEYS);
        }
    }
}

/* Ends an open stretch with a wait. For an event signal (other than at the
   top of the pipe), a sync's fence and a list's end, whose fences free
   memory the list reads. A release at the bottom of the 3D pipe does not
   wait for compute jobs, so another queue could read their result too
   early; deko3d documents that the 3D wait for idle covers them. The
   Switch 2 driver does as much: a compute wait for idle and a release on the
   compute engine. */
static void compute_wait(NvnQueueHost *q)
{
    if (!q->compute.open) {
        return;
    }
    dkCmdBufBarrier(q->cb, DkBarrier_Primitives, 0);
    q->compute.open = false;
}

/* q is about to dispatch compute shader key: counted in an open stretch, and
   logged once with the shader before it. */
static void compute_order_cs(NvnQueueHost *q, uint64_t key)
{
    if (!q->compute.open) {
        return;
    }
    g_co_cs++;
    if (!key_note(g_co_cskey, &g_co_ncskey, CO_KEYS, key)) {
        return;
    }
    const uint32_t n = q->compute.nkeys;
    O2N_INFO("NVN: queue %u: after compute shader %016lx (the last of %u since the last barrier "
             "that waited for compute work) comes compute shader %016lx, with %s in between "
             "(line %u of at most %u about such shaders)",
             queue_index(q) + 1, LU(n ? q->compute.keys[n - 1] : 0), n, LU(key),
             k_co_gap[compute_gap(q)], g_co_ncskey, CO_KEYS);
}

/* --- clears that repeat (gpu_clear_skip: o2n/config.h, o2n/clearskip.h) ------
 *
 * A clear equal to the armed one is not sent. One tracker does for every
 * queue: the service thread replays submits one after the other, and
 * nothing is armed where one starts or ends. A submit's clears count only
 * once it has bound targets and set scissor 0 itself; before that the GPU's
 * state may differ from the replay's. */
static O2nClearSkip g_cs;
_Static_assert(sizeof(RecRenderTargets) <= O2N_CS_TARGETS_MAX, "clear skip targets");
static uint32_t g_clear_skip_mode;
static bool g_clear_skip = true;
static bool g_cs_bound, g_cs_scissor; /* this submit has done each */

/* Since the last frame pacing summary: clears not sent, and what disarmed
   one: a record (its OP_*) or one of these reasons. */
enum { CS_WHY_BIND = OP_COUNT, CS_WHY_CLEAR, CS_WHY_SUBMIT, CS_WHY_NOBIND, CS_WHY_COUNT };
static const char *const k_cs_why[CS_WHY_COUNT - OP_COUNT] = {
    [CS_WHY_BIND - OP_COUNT] = "a bind of other targets",
    [CS_WHY_CLEAR - OP_COUNT] = "a clear that differs",
    [CS_WHY_SUBMIT - OP_COUNT] = "a submit's start or end",
    [CS_WHY_NOBIND - OP_COUNT] = "a clear whose submit set neither targets nor scissor 0",
};
static uint32_t g_cs_disarm[CS_WHY_COUNT];
static uint64_t g_cs_skipped;

/* async_submit: from here on queue work goes through the post thread. */
void o2n_nvn_set_async_submit(bool async)
{
    __atomic_store_n(&g_nvn_post.on, async, __ATOMIC_RELEASE);
}

void o2n_nvn_set_clear_skip(uint32_t mode)
{
    o2n_cs_reset(&g_cs);
    g_clear_skip = mode != O2N_CLEAR_SKIP_OFF;
    g_clear_skip_mode = mode;
}

/* Nothing more is armed; a clear that was counts for why. */
static void cs_disarm(uint32_t why)
{
    g_cs_disarm[why] += g_cs.armed;
    o2n_cs_reset(&g_cs);
}

/* The records an armed clear survives. They write no memory and set nothing
   a clear looks at: it ignores blending, the depth and stencil tests, the
   polygon state and the viewport, and scissor 0 is compared when the next
   clear comes. Target binds and clears are here because their own replay
   judges them. Not here, among others: rasterizer discard, multisample and
   the small dynamic state. */
static const bool k_cs_keeps[OP_COUNT] = {
    [OP_RENDER_TARGETS] = true, [OP_CLEAR_COLOR] = true,   [OP_CLEAR_DS] = true,
    [OP_VIEWPORTS] = true,      [OP_DEPTH_RANGES] = true,  [OP_SCISSORS] = true,
    [OP_BLEND] = true,          [OP_DEPTH_STENCIL] = true, [OP_DEPTH_BOUNDS] = true,
    [OP_POLYGON] = true,        [OP_POLY_OFFSET] = true,   [OP_PRIM_RESTART] = true,
    [OP_PATCH_SIZE] = true,     [OP_BARRIER] = true,
};

static bool cs_keeps(uint32_t op)
{
    if (op == OP_COLOR || op == OP_CHMASK) {
        /* The logic op and the channel mask matter to colour clears only.
           The values start with their kind; 2 is OP_CLEAR_DS's. */
        uint32_t kind;
        if (!g_cs.armed || g_cs.values_size < sizeof(kind)) {
            return false;
        }
        memcpy(&kind, g_cs.values, sizeof(kind));
        return kind == 2;
    }
    return op < OP_COUNT && k_cs_keeps[op];
}

/* A submit starts or ends. */
static void cs_submit_edge(void)
{
    cs_disarm(CS_WHY_SUBMIT);
    g_cs_bound = g_cs_scissor = false;
}

/* A target with nothing but what it is: o2n_cs_* compares bytes. */
static inline RecTarget cs_target(const RecTarget *t)
{
    _Static_assert(sizeof(RecTarget) == 8 + sizeof(NvnView) && sizeof(NvnView) == 16,
                   "no padding, which would hold chance bytes");
    return (RecTarget){.tex = t->tex, .view = t->view};
}

/* The targets of r that are in use; all else in *t is 0. */
static void cs_targets(const RecRenderTargets *r, RecRenderTargets *t)
{
    const uint32_t n = r->ncolor < 8 ? r->ncolor : 8;
    t->ncolor = n;
    t->reserved = 0;
    t->depth = cs_target(&r->depth);
    for (uint32_t i = 0; i < 8; i++) {
        t->color[i] = i < n ? cs_target(&r->color[i]) : (RecTarget){0};
    }
}

/* Whether a clear of the bound targets can be left out as a repeat. values:
   its n words, the kind first. If not, it is the armed one from now on. */
static bool cs_repeat(const NvnReplayState *rs, const uint32_t *values, uint32_t n)
{
    if (!g_clear_skip) {
        return false;
    }
    if (!(g_cs_bound && g_cs_scissor && rs->rt.set && rs->view.scissor0_set)) {
        cs_disarm(CS_WHY_NOBIND);
        return false;
    }
    RecRenderTargets targets;
    cs_targets(&rs->rt.last, &targets);
    const bool had_one = g_cs.armed;
    const DkScissor *sc = &rs->view.scissor0;
    const bool same = o2n_cs_clear(&g_cs, &targets, sizeof(targets), values, n * sizeof(*values),
                                   true, sc->x, sc->y, sc->width, sc->height);
    if (same) {
        g_cs_skipped++;
    } else {
        g_cs_disarm[CS_WHY_CLEAR] += had_one;
    }
    return same;
}

/* --- shader bindings -------------------------------------------------------- */

/* What one graphics stage binds. Gathered first, so that neighbouring slots
   go out in one deko3d call: each call costs the CPU its set-up, and one for
   textures a macro on the GPU as well. A slot is valid where its bit in the
   mask is set; the rest is never written (a clear of all of it for each
   stage of each draw would cost more than the binds). */
typedef struct {
    uint32_t ubo_m, sbuf_m, tex_m, img_m;
    DkBufExtents ubo[DK_NUM_UNIFORM_BUFS], sbuf[DK_NUM_STORAGE_BUFS];
    DkResHandle tex[DK_NUM_TEXTURE_BINDINGS], img[DK_NUM_IMAGE_BINDINGS];
} StageBinds;

/* Takes the lowest run of set bits out of *m (not 0). */
static inline uint32_t bind_run(uint32_t *m, uint32_t *len)
{
    /* Adding the lowest bit carries through the run and sets the bit
       behind it, bit 32 at most. */
    const uint64_t carried = (uint64_t)*m + (*m & -*m);
    const uint32_t first = (uint32_t)__builtin_ctz(*m);
    *len = (uint32_t)__builtin_ctzll(carried) - first;
    *m &= (uint32_t)carried;
    g_bc_calls++;
    return first;
}

static void bc_send(DkCmdBuf cb, DkStage st, const StageBinds *w)
{
    uint32_t m, at, len;
    for (m = w->ubo_m; m;) {
        at = bind_run(&m, &len);
        dkCmdBufBindUniformBuffers(cb, st, at, w->ubo + at, len);
    }
    for (m = w->sbuf_m; m;) {
        at = bind_run(&m, &len);
        dkCmdBufBindStorageBuffers(cb, st, at, w->sbuf + at, len);
    }
    for (m = w->tex_m; m;) {
        at = bind_run(&m, &len);
        dkCmdBufBindTextures(cb, st, at, w->tex + at, len);
    }
    for (m = w->img_m; m;) {
        at = bind_run(&m, &len);
        dkCmdBufBindImages(cb, st, at, w->img + at, len);
    }
}

/* One binding: into the stage's gathered ones, or sent at once without any
   (compute) and for a slot deko3d does not have. */
static void bind_ubo(DkCmdBuf cb, StageBinds *w, DkStage st, uint32_t b, DkBufExtents e)
{
    if (w && b < DK_NUM_UNIFORM_BUFS) {
        w->ubo_m |= 1u << b;
        w->ubo[b] = e;
    } else {
        g_bc_calls++;
        dkCmdBufBindUniformBuffers(cb, st, b, &e, 1);
    }
}

static void bind_sbuf(DkCmdBuf cb, StageBinds *w, DkStage st, uint32_t b, DkBufExtents e)
{
    if (w && b < DK_NUM_STORAGE_BUFS) {
        w->sbuf_m |= 1u << b;
        w->sbuf[b] = e;
    } else {
        g_bc_calls++;
        dkCmdBufBindStorageBuffers(cb, st, b, &e, 1);
    }
}

static void bind_tex(DkCmdBuf cb, StageBinds *w, DkStage st, uint32_t b, DkResHandle h)
{
    if (w && b < DK_NUM_TEXTURE_BINDINGS) {
        w->tex_m |= 1u << b;
        w->tex[b] = h;
    } else {
        g_bc_calls++;
        dkCmdBufBindTextures(cb, st, b, &h, 1);
    }
}

static void bind_img(DkCmdBuf cb, StageBinds *w, DkStage st, uint32_t b, DkResHandle h)
{
    if (w && b < DK_NUM_IMAGE_BINDINGS) {
        w->img_m |= 1u << b;
        w->img[b] = h;
    } else {
        g_bc_calls++;
        dkCmdBufBindImages(cb, st, b, &h, 1);
    }
}

/* The shader for deko3d stage st in program slot (there is one at most).
   NULL: none, or the program is not loaded. */
static NvnShader *prog_stage_shader(uint32_t slot, uint32_t st)
{
    const NvnProgHost *p = nvn_prog_host(slot);
    const uint32_t n = p && p->state == 1 ? p->n : 0;
    for (uint32_t i = 0; i < n; i++) {
        if (p->sh[i]->dk_stage == st) {
            return p->sh[i];
        }
    }
    return NULL;
}

/* The NVN stage a deko3d stage stands for (k_dk_stage the other way). */
static const uint8_t k_nvn_stage[DkStage_Compute + 1] = {
    [DkStage_Vertex] = NVN_STAGE_VERTEX,     [DkStage_TessCtrl] = NVN_STAGE_TESS_CONTROL,
    [DkStage_TessEval] = NVN_STAGE_TESS_EVALUATION, [DkStage_Geometry] = NVN_STAGE_GEOMETRY,
    [DkStage_Fragment] = NVN_STAGE_FRAGMENT, [DkStage_Compute] = NVN_STAGE_COMPUTE,
};

/* The handle behind a shader's texture binding. A texture query on an image
   (TXQ) names an image slot: its handle works as a texture's, sampler 0. */
static inline DkResHandle tex_handle(const NvnReplayState *rs, uint32_t ns, uint32_t slot)
{
    return (DkResHandle)(slot & O2N_PACK_TEX_FROM_IMAGE ? rs->bound.img[ns][slot & 7]
                                                        : rs->bound.tex[ns][slot & 31]);
}

/* --- diagnostics: what the shaders of a draw or dispatch read ----------------- */

/* Whether this is the first draw of a program whose vertex shader reads its
   own constants (32 programs at most). */
static SELDOM bool own_first(const NvnReplayState *rs)
{
    static uint64_t seen[32];
    static uint32_t n;
    const uint32_t slot = rs->prog.gfx[DkStage_Vertex];
    const NvnShader *vs = slot && n < 32 ? prog_stage_shader(slot, DkStage_Vertex) : NULL;
    return vs && reads_bank(vs, O2N_PACK_CBUF_OWN) && key_note(seen, &n, 32, slot);
}

/* A constant bank of the shader: its first 8 words. */
static void skip_log_cbuf(const NvnReplayState *rs, const char *tag, uint32_t st, uint32_t ns,
                          const NvnShader *s, const NvnBind *b)
{
    uint64_t at = 0, size = 0;
    const void *cpu = NULL;
    const uint32_t game = b->slot - O2N_PACK_CBUF_GAME;
    if (b->slot == O2N_PACK_CBUF_OWN) {
        at = s->c1_gpu;
        size = s->c1_size;
        cpu = at ? c1_cpu(at) : NULL;
    } else if (game < 16) {
        at = rs->bound.ubo[ns][game][0];
        size = rs->bound.ubo[ns][game][1];
        cpu = at && size >= 32 ? gpu_cpu_any(at, 32) : NULL;
    }
    uint32_t w[8] = {0};
    if (cpu && size >= sizeof(w)) {
        memcpy(w, cpu, sizeof(w));
    }
    O2N_INFO("NVN: %s:   stage %u shader %016lx binding %u = bank %u at 0x%lx (0x%lx "
             "bytes)%s %08x %08x %08x %08x %08x %08x %08x %08x",
             tag, st, (unsigned long)s->key, (unsigned)b->binding, (unsigned)b->slot,
             (unsigned long)at, (unsigned long)size, cpu ? ":" : ", words not readable:", w[0],
             w[1], w[2], w[3], w[4], w[5], w[6], w[7]);
}

/* A storage buffer from a game slot (or a uniform one read as such): its
   first 4 words and the pool it is in, -1 for one not known. */
static void skip_log_sbuf(const NvnReplayState *rs, const char *tag, uint32_t st, uint32_t ns,
                          const NvnShader *s, const NvnBind *b)
{
    const bool uniform = (b->slot & ~15u) == O2N_PACK_SBUF_FROM_UBO;
    if (!uniform && b->slot >= 16) {
        return;
    }
    const uint32_t slot = b->slot & 15u;
    const uint64_t *buf = uniform ? rs->bound.ubo[ns][slot] : rs->bound.ssbo[ns][slot];
    const void *cpu = buf[0] && buf[1] >= 16 ? gpu_cpu_any(buf[0], 16) : NULL;
    const int pool = buf[0] ? o2n_nvn_gpu_pool(buf[0]) : 0;
    uint32_t w[4] = {0};
    if (cpu) {
        memcpy(w, cpu, sizeof(w));
    }
    O2N_INFO("NVN: %s:   stage %u shader %016lx storage binding %u = %s slot %u at "
             "0x%lx (0x%lx bytes, pool %d flags 0x%x)%s %08x %08x %08x %08x",
             tag, st, (unsigned long)s->key, (unsigned)b->binding,
             uniform ? "uniform buffer" : "storage buffer", slot, (unsigned long)buf[0],
             (unsigned long)buf[1], pool, pool > 0 ? g_nvn.pools[pool - 1].flags : 0u,
             cpu ? ":" : ", words not readable:", w[0], w[1], w[2], w[3]);
}

/* A texture: its handle, and what the descriptor in the bound pool says. */
static void skip_log_tex(const NvnReplayState *rs, const char *tag, uint32_t st, uint32_t ns,
                         const NvnShader *s, const NvnBind *b)
{
    const uint32_t h = (uint32_t)tex_handle(rs, ns, b->slot), id = h & 0xFFFFFu;
    const uint32_t *d = NULL;
    if (rs->bound.tex_pool[0] && id < rs->bound.tex_pool[1]) {
        d = (const uint32_t *)gpu_cpu_any(rs->bound.tex_pool[0] + id * 32ull, 32);
    }
    O2N_INFO("NVN: %s:   stage %u shader %016lx texture binding %u: handle 0x%08x, "
             "descriptor %u: image at 0x%lx, %ux%u%s",
             tag, st, (unsigned long)s->key, (unsigned)b->binding, h, id,
             d ? (unsigned long)tic_addr(d) : 0ul, d ? (d[4] & 0xFFFFu) + 1 : 0,
             d ? (d[5] & 0xFFFFu) + 1 : 0, d ? "" : " (descriptor not readable)");
}

/* All a shader reads. tag tells why: "gpu_skip" for work left out (the first
   8 draws and 8 dispatches), "own constants" for own_first. */
static SELDOM void skip_log_shader(const NvnQueueHost *q, const char *tag, uint32_t st,
                            const NvnShader *s)
{
    const NvnReplayState *rs = &q->rs;
    const uint32_t ns = k_nvn_stage[st];
    for (uint32_t k = 0; k < s->ncbuf; k++) {
        skip_log_cbuf(rs, tag, st, ns, s, &s->cbuf[k]);
    }
    for (uint32_t k = 0; k < s->nsbuf; k++) {
        skip_log_sbuf(rs, tag, st, ns, s, &s->sbuf[k]);
    }
    for (uint32_t k = 0; k < s->ntex; k++) {
        skip_log_tex(rs, tag, st, ns, s, &s->tex[k]);
    }
}

/* The shaders of the programs bound for graphics. */
static SELDOM void skip_log_stages(const NvnQueueHost *q, const char *tag)
{
    for (uint32_t st = 0; st < DkStage_MaxGraphics; st++) {
        const NvnShader *s = prog_stage_shader(q->rs.prog.gfx[st], st);
        if (s) {
            skip_log_shader(q, tag, st, s);
        }
    }
}

/* Up to IDX_SHOWN indices at ib as text, each after a space. */
#define IDX_SHOWN 12u
#define IDX_TEXT (IDX_SHOWN * 11u + 1) /* " 4294967295" */
static void idx_text(char text[IDX_TEXT], const uint8_t *ib, uint32_t width, uint32_t n)
{
    char *end = text;
    *end = 0;
    for (const uint8_t *last = ib + (size_t)n * width; ib < last; ib += width) {
        uint32_t index = 0;
        memcpy(&index, ib, width);
        end += snprintf(end, (size_t)(text + IDX_TEXT - end), " %u", index);
    }
}

/* An indexed draw: its first indices, then its shaders. */
static SELDOM void skip_log_idx(NvnQueueHost *q, const RecDrawIdx *r, const char *tag)
{
    static const uint8_t k_width[] = {1, 2}; /* DkIdxFormat; what follows has 4 */
    const uint32_t width = r->type < 2 ? k_width[r->type] : 4;
    const uint32_t n = r->count < IDX_SHOWN ? r->count : IDX_SHOWN;
    const uint8_t *const ib = r->ib ? gpu_cpu_any(r->ib, (uint64_t)n * width) : NULL;
    char text[IDX_TEXT] = " not readable";
    if (ib) {
        idx_text(text, ib, width, n);
    }
    O2N_INFO("NVN: %s: on queue %u, %u indices of type %u at 0x%lx (%s), %u instances beginning "
             "with %u, base vertex %d",
             tag, queue_index(q) + 1, r->count, r->type, LU(r->ib), *text ? text + 1 : "",
             r->instances, r->base_instance, r->base_vertex);
    skip_log_stages(q, tag);
}

/* A direct draw gpu_skip left out: logged when its vertices times instances
   are more than twice the most logged so far. Shows whether the draws of a
   listed shader ever ask for far more work than usual. */
static SELDOM void skip_big(const NvnQueueHost *q, uint32_t count, uint32_t inst)
{
    static uint64_t most;
    const uint64_t work = (uint64_t)count * (inst ? inst : 1);
    if (work <= 2 * most) {
        return;
    }
    most = work;
    O2N_INFO("NVN: gpu_skip: queue %u: no larger draw was left out until now than %u vertices in "
             "%u instances",
             queue_index(q) + 1, count, inst);
}

/* A dispatch gpu_skip left out, the first 8. groups NULL: indirect. */
static SELDOM void skip_log_dispatch(const NvnQueueHost *q, const NvnShader *cs, const uint32_t *groups)
{
    static uint32_t told;
    if (told == 8) {
        return;
    }
    told++;
    static const uint32_t none[3];
    const uint32_t *g = groups ? groups : none;
    O2N_INFO("NVN: gpu_skip: queue %u: compute shader %016lx did not run for %u x %u x %u groups%s",
             queue_index(q) + 1, (unsigned long)cs->key, g[0], g[1], g[2],
             groups ? "" : " (indirect)");
    skip_log_shader(q, "gpu_skip", DkStage_Compute, cs);
}

/* gpu_marks: the handles each queue bound last, [0] for its graphics stages
   and [1] for compute. A mark takes them along for the draw or dispatch
   behind it. */
#define MK_TEX 6u
typedef struct {
    uint32_t h[MK_TEX]; /* the first of them */
    uint8_t n, total; /* handles kept, and bound */
    uint8_t img;      /* bit i: h[i] is an image's */
} MkTex;
static MkTex g_mk_cur[NVN_MAX_QUEUES][2];
static bool g_mk_want;

static void mk_tex(uint32_t qi, bool compute, uint32_t h, bool image)
{
    if (!g_mk_want || qi >= NVN_MAX_QUEUES) {
        return;
    }
    MkTex *m = &g_mk_cur[qi][compute];
    if (m->n < MK_TEX) {
        m->h[m->n] = h;
        m->img |= (uint8_t)(image << m->n);
        m->n++;
    }
    m->total += m->total < UINT8_MAX;
}

/* What is wrong with descriptor id of the bound texture pool: the end of a
   sentence, or NULL if nothing is or the CPU cannot tell. */
static SELDOM const char *tic_fault(const NvnReplayState *rs, uint32_t id)
{
    if (id >= rs->bound.tex_pool[1]) {
        return "is past the bound pool";
    }
    const uint32_t *const d = tic_words(rs, id);
    if (!d || tic_addr(d)) {
        return NULL;
    }
    uint32_t any = 0;
    for (uint32_t i = 0; i < 6; i++) { /* the last two: levels and filter options */
        any |= d[i];
    }
    return any ? "has image address 0" : "is empty (image address 0)";
}

/* With diagnostics on: logs a texture or image binding whose handle leads
   nowhere: its descriptor has image address 0 (number 0, an empty one, one
   never written), where the GPU then reads, or is not in the bound pool.
   Once for each shader and binding, TEX0_MAX lines at most. */
#define TEX0_MAX 24u
static uint64_t g_tex0_seen[TEX0_MAX];
static uint32_t g_tex0_n;
static SELDOM void tex0_check(const NvnReplayState *rs, const NvnShader *s, uint32_t binding,
                       uint32_t slot, uint32_t h, bool image)
{
    const uint32_t id = h & 0xFFFFFu;
    const bool look = g_tex0_n < TEX0_MAX && rs->bound.tex_pool[0];
    const char *const fault = look ? tic_fault(rs, id) : NULL;
    if (!fault) {
        return;
    }
    const uint64_t place = (uint64_t)binding << 56 ^ (uint64_t)image << 63;
    if (key_note(g_tex0_seen, &g_tex0_n, TEX0_MAX, s->key ^ place)) {
        O2N_ERR("NVN: shader %016lx (deko3d stage %u) uses %s binding %u, in the game slot 0x%x, "
                "with handle 0x%08x, but descriptor %u %s",
                (unsigned long)s->key, s->dk_stage, image ? "image" : "texture", binding, slot, h,
                id, fault);
    }
}

static uint64_t g_presents_seen; /* the game's presents so far (pass_present) */

/* --- raw global memory --------------------------------------------------------
 *
 * A shader may load an address from memory and go through it (the
 * translator's GlobalToStorage.TryGenerateRawStorageOp). That address is
 * the game's: the CPU address of pool memory, which on a Switch 2 is the GPU
 * one too, or an address in a virtual pool's GPU range. The translated code
 * looks for the block it is in in a table, adds that block's delta, and
 * accesses the sum in one large storage buffer, the window
 * (IGpuAccessor.QueryHostRawWindow).
 *
 * The table is RAW_ENTRIES RawRow, sorted by start; row 0 is empty, rows not
 * used start at ~0. What it holds:
 *  - pool memory by CPU address: a pool with one block over all of it gives
 *    one row, any other a row for each run of windows on the same partial
 *    block, clipped to that run so that no two rows overlap;
 *  - by the GPU addresses the runtime itself hands out (GetBufferAddress,
 *    BufferGetAddress): whole-pool blocks, partial blocks, virtual pools.
 *
 * A storage buffer reaches 4 GiB. Window 0 starts at the lowest block.
 * Window 1 (O2N_PACK_SBUF_RAW2) starts at the lowest block that window 0
 * does not hold to its end; its rows' deltas have 1 << 32 added, so the high
 * word of the moved address picks the window. What neither holds is left
 * out: accesses there do nothing. For shaders translated for one window a
 * second table leaves window 1's rows out as well.
 *
 * Tables are made again when GPU blocks came or went, once a frame at most,
 * each time in the next of RAW_SLOTS places: the GPU may still read the
 * last ones. */
#define RAW_ENTRIES 8192u
#define RAW_SLOTS 4u
#define RAW_TABLE (RAW_ENTRIES * sizeof(RawRow))
#define RAW_TABLES (2u * RAW_SLOTS) /* place s: table s, and RAW_SLOTS + s for one window */
#define RAW_WINDOW (1ull << 32)

/* As the shaders read it; end is exclusive. */
typedef struct {
    uint64_t start, end, delta;
    uint32_t hint, unused; /* hint 0: none */
} RawRow;
_Static_assert(sizeof(RawRow) == 32, "raw table row");

typedef struct {
    uint64_t lo, hi, gpu; /* the addresses, and where the GPU has them */
    uint32_t win;
} RawEnt;

/* A table in the making. */
typedef struct {
    RawEnt *e;
    uint32_t n, lost;
} RawList;

static DkMemBlock g_raw_mb;
static bool g_raw_failed;
static uint32_t g_raw_built;        /* g_raw_gen at the last build */
static uint64_t g_raw_frame = ~0ull; /* ... and its frame */
static uint32_t g_raw_slot, g_raw_n[RAW_TABLES];
static uint64_t g_raw_base, g_raw_base1; /* the windows; base1 0: not needed */

static void raw_add(RawList *l, uint64_t lo, uint64_t size, uint64_t gpu)
{
    if (!size || lo + size < lo) {
        return;
    }
    if (l->n == RAW_ENTRIES - 1) {
        l->lost++;
        return;
    }
    l->e[l->n++] = (RawEnt){.lo = lo, .hi = lo + size, .gpu = gpu};
}

static int raw_cmp(const void *a, const void *b)
{
    const uint64_t x = ((const RawEnt *)a)->lo, y = ((const RawEnt *)b)->lo;
    return (x > y) - (x < y);
}

static RawRow *raw_table(uint32_t s)
{
    return (RawRow *)dkMemBlockGetCpuAddr(g_raw_mb) + (size_t)s * RAW_ENTRIES;
}

/* The rows of one pool. */
static void raw_add_pool(RawList *l, const NvnPoolHost *h)
{
    const uint64_t cpu = (uint64_t)(uintptr_t)h->cpu;
    const bool whole = __atomic_load_n(&h->state, __ATOMIC_ACQUIRE) == 1 && h->gpu;
    if (whole) {
        raw_add(l, h->gpu, h->size, h->gpu);
    }
    if (!cpu || (h->flags & NVN_POOL_VIRTUAL)) {
        return;
    }
    for (const NvnRange *r = h->part.list; r; r = r->next) {
        raw_add(l, r->gpu, r->hi - r->lo, r->gpu);
    }
    if (whole) {
        raw_add(l, cpu, h->size, h->gpu);
        return;
    }
    NvnRange **win = __atomic_load_n(&h->part.win, __ATOMIC_ACQUIRE);
    const uint32_t nwin = win ? h->part.nwin : 0;
    for (uint32_t w = 0, next; w < nwin; w = next) {
        const NvnRange *r = __atomic_load_n(&win[w], __ATOMIC_ACQUIRE);
        next = w + 1;
        while (next < nwin && __atomic_load_n(&win[next], __ATOMIC_ACQUIRE) == r) {
            next++;
        }
        if (!r) {
            continue;
        }
        uint64_t lo = (uint64_t)w << NVN_RANGE_SHIFT, hi = (uint64_t)next << NVN_RANGE_SHIFT;
        lo = lo < r->lo ? r->lo : lo;
        hi = hi > r->hi ? r->hi : hi;
        if (lo < hi) {
            raw_add(l, cpu + lo, hi - lo, r->gpu + (lo - r->lo));
        }
    }
}

/* Places the windows and drops what is in neither. base1 0: window 0 holds
   all that is left. Returns how many rows are window 1's. */
static uint32_t raw_windows(RawList *l, uint64_t *base, uint64_t *base1)
{
    uint64_t b0 = ~0ull, b1 = ~0ull;
    for (uint32_t k = 0; k < l->n; k++) {
        b0 = l->e[k].gpu < b0 ? l->e[k].gpu : b0;
    }
    for (uint32_t k = 0; k < l->n; k++) {
        const RawEnt *e = &l->e[k];
        if (e->gpu - b0 + (e->hi - e->lo) > RAW_WINDOW && e->gpu < b1) {
            b1 = e->gpu;
        }
    }
    uint32_t kept = 0, second = 0;
    for (uint32_t k = 0; k < l->n; k++) {
        RawEnt e = l->e[k];
        const uint64_t size = e.hi - e.lo;
        e.win = e.gpu - b0 + size > RAW_WINDOW;
        if (e.win && e.gpu - b1 + size > RAW_WINDOW) {
            l->lost++;
            continue;
        }
        second += e.win;
        l->e[kept++] = e;
    }
    *base = l->n ? b0 : 0;
    *base1 = second ? b1 : 0;
    l->n = kept;
    return second;
}

/* Writes the sorted rows to table s, window 1's only with both. */
static void raw_write(uint32_t s, const RawList *l, bool both, uint64_t base, uint64_t base1)
{
    RawRow *row = raw_table(s);
    uint32_t n = 0;
    for (uint32_t k = 0; k < l->n; k++) {
        const RawEnt *e = &l->e[k];
        if (e->win && !both) {
            continue;
        }
        n++;
        row[n].start = e->lo;
        row[n].end = e->hi;
        row[n].delta = e->gpu - e->lo - (e->win ? base1 - RAW_WINDOW : base);
    }
    /* Rows the table had more of before. */
    for (uint32_t k = n + 1; k <= g_raw_n[s]; k++) {
        row[k].start = ~0ull;
        row[k].end = 0;
        row[k].delta = 0;
    }
    g_raw_n[s] = n;
}

static SELDOM void raw_build(DkCmdBuf cb)
{
    RawList l = {.e = malloc(sizeof(RawEnt) * (RAW_ENTRIES - 1))};
    if (!l.e) {
        return;
    }
    const uint32_t top = nvn_pools_top();
    for (uint32_t i = 0; i < top; i++) {
        const NvnPoolHost *h = &g_nvn.pools[i];
        if (__atomic_load_n(&h->used, __ATOMIC_ACQUIRE) && !(h->flags & NVN_POOL_SHADER_CODE)) {
            raw_add_pool(&l, h);
        }
    }
    uint64_t base, base1;
    const uint32_t second = raw_windows(&l, &base, &base1);
    qsort(l.e, l.n, sizeof(*l.e), raw_cmp);
    uint32_t overlaps = 0;
    for (uint32_t k = 1; k < l.n; k++) {
        overlaps += l.e[k].lo < l.e[k - 1].hi;
    }
    if (overlaps) {
        ONCE("NVN: raw global memory: in the pool table %u entries begin inside the one before "
             "them (GPU and CPU addresses of pools collide); a lookup there can go wrong",
             overlaps);
    }
    const uint32_t s = (g_raw_slot + 1) % RAW_SLOTS;
    raw_write(s, &l, true, base, base1);
    raw_write(RAW_SLOTS + s, &l, false, base, base1);
    /* This place was in use RAW_SLOTS builds ago and may be in the L2. */
    dkCmdBufBarrier(cb, (g_l2_wait & 1) ? DkBarrier_Full : DkBarrier_None,
                    DkInvalidateFlags_L2Cache | DkInvalidateFlags_Shader);
    static uint32_t told;
    if (l.n > told) {
        told = l.n * 2;
        O2N_INFO("NVN: raw global memory: shaders can reach %u block(s) by address; the first "
                 "window begins at GPU 0x%lx, the second, with %u of them, at 0x%lx",
                 l.n, (unsigned long)base, second, (unsigned long)base1);
    }
    if (l.lost) {
        ONCE("NVN: raw global memory: %u block(s) are out of reach for shaders, as the table ends "
             "at %u or as they lie outside both windows of 4 GiB; what a shader does there has no "
             "effect",
             l.lost, RAW_ENTRIES - 1);
    }
    free(l.e);
    g_raw_base1 = base1;
    g_raw_base = base;
    g_raw_slot = s; /* the shaders' from the next binding on */
}

/* Memory for the tables, empty; behind them the write log. */
static SELDOM bool raw_alloc(void)
{
    const uint32_t size = RAW_TABLES * RAW_TABLE + DK_MEMBLOCK_ALIGNMENT;
    DkMemBlockMaker mk;
    dkMemBlockMakerDefaults(&mk, g_nvn.dev, size);
    g_raw_mb = memblock_create(&mk);
    if (!g_raw_mb) {
        O2N_ERR("NVN: raw global memory: the tables of pools did not get memory; what shaders do "
                "at addresses they load has no effect");
        return false;
    }
    memset(dkMemBlockGetCpuAddr(g_raw_mb), 0, size);
    for (uint32_t s = 0; s < RAW_TABLES; s++) {
        RawRow *row = raw_table(s);
        for (uint32_t k = 1; k < RAW_ENTRIES; k++) {
            row[k].start = ~0ull;
        }
    }
    return true;
}

/* Brings the tables up to date (g_raw_built names the build in use): made at
   the first need, then again after GPU blocks came or went, at most once a
   frame. False: there is no memory for them. */
static bool raw_refresh(DkCmdBuf cb)
{
    if (!g_raw_mb && !g_raw_failed) {
        g_raw_failed = !raw_alloc();
    }
    if (g_raw_failed) {
        return false;
    }
    const uint32_t gen = __atomic_load_n(&g_raw_gen, __ATOMIC_ACQUIRE);
    if (gen != g_raw_built && g_presents_seen != g_raw_frame) {
        g_raw_frame = g_presents_seen;
        g_raw_built = gen;
        raw_build(cb);
    }
    return true;
}

/* What goes behind a raw binding slot (nvn_pack.h O2N_PACK_SBUF_POOLS,
   _POOL_LOG, _RAW, _RAW2). two: the shader knows window 1. */
static DkBufExtents raw_stage(DkCmdBuf cb, uint32_t slot, bool two)
{
    const bool there = raw_refresh(cb);
    if (!there) {
        return (DkBufExtents){0, 0};
    }
    const DkGpuAddr tables = dkMemBlockGetGpuAddr(g_raw_mb);
    uint64_t base = g_raw_base;
    switch (slot) {
    case O2N_PACK_SBUF_POOLS:
        return (DkBufExtents){tables + (two ? g_raw_slot : RAW_SLOTS + g_raw_slot) * RAW_TABLE,
                              RAW_TABLE};
    case O2N_PACK_SBUF_POOL_LOG:
        /* Shaders set a bit here for each row they stored through. Nobody
           reads it. */
        return (DkBufExtents){tables + RAW_TABLES * RAW_TABLE, DK_MEMBLOCK_ALIGNMENT};
    case O2N_PACK_SBUF_RAW2:
        /* Not needed: anything bound does, as no row leads there. */
        base = g_raw_base1 ? g_raw_base1 : base;
        break;
    }
    return (DkBufExtents){base, base ? 0xFFFFFFFCu : 0};
}

/* Whether game address a is in a row of table s. */
static bool raw_find(uint32_t s, uint64_t a)
{
    const RawRow *row = raw_table(s);
    uint32_t below = 0, above = g_raw_n[s] + 1; /* below starts at or before a */
    while (above - below > 1) {
        const uint32_t mid = below + (above - below) / 2;
        if (row[mid].start <= a) {
            below = mid;
        } else {
            above = mid;
        }
    }
    return below && a < row[below].end;
}

/* Diagnostics: takes the first storage buffer of a shader with raw global
   memory as a list of 8-byte addresses and logs how many of them the pool
   table has. Such a buffer can list indirect draw records that the shader
   resets through raw memory: one the table does not have keeps its old
   contents. */
static SELDOM void raw_note(const NvnReplayState *rs, const NvnShader *s, uint32_t ns)
{
    const uint64_t *list = NULL;
    uint32_t n = 0;
    for (uint32_t j = 0; j < s->nsbuf && !list && g_raw_mb; j++) {
        const uint32_t slot = s->sbuf[j].slot;
        const uint64_t *buf = slot < 16 ? rs->bound.ssbo[ns][slot] : NULL;
        if (buf && buf[0] && buf[1] >= 8) {
            n = (uint32_t)((buf[1] < (512u << 10) ? buf[1] : (512u << 10)) / 8);
            list = (const uint64_t *)gpu_cpu_any(buf[0], (uint64_t)n * 8);
        }
    }
    uint32_t used = 0, missing = 0;
    uint64_t first = 0;
    for (uint32_t i = 0; list && i < n; i++) {
        const uint64_t a = list[i];
        used += a != 0;
        if (a && !raw_find(g_raw_slot, a)) {
            first = missing++ ? first : a;
        }
    }
    O2N_INFO("NVN: frame %lu, shader %016lx (raw global memory): its first storage buffer %s %u "
             "words that are not 0; %u of them are in the pool table and %u in no entry (first "
             "0x%lx); the table has %u entries",
             LU(g_presents_seen), LU(s->key), list ? "has" : "is not readable:", used,
             used - missing, missing, LU(first), g_raw_n[g_raw_slot]);
}

/* --- the bindings of a stage --------------------------------------------------
 *
 * From the replay's state to the bindings of shader s (deko3d stage st, NVN
 * stage ns). w: gathered there (a graphics stage); NULL: sent one by one
 * (compute). */

/* A shader reads a constant bank that has nothing behind it: the first
   UNBOUND_LOGGED times it is logged with the reason. */
#define UNBOUND_LOGGED 8u
static SELDOM void unbound_cbuf_log(const NvnShader *s, uint32_t bank)
{
    if (g_unbound_cbuf == UNBOUND_LOGGED) {
        return;
    }
    g_unbound_cbuf++;
    const char *why = "at that slot (bank - 3) no uniform buffer of the game is bound";
    if (bank == O2N_PACK_CBUF_OWN) {
        why = "its own constants were not kept";
    } else if (bank == O2N_PACK_CBUF_C2) {
        why = "the block for it failed";
    }
    O2N_INFO("NVN: shader %016lx (deko3d stage %u) reads constant bank %u: %s", LU(s->key),
             s->dk_stage, bank, why);
}

/* One of the banks the game does not bind. {0, 0}: no such bank, or it has no
   memory. */
static inline DkBufExtents stage_bank(DkCmdBuf cb, NvnReplayState *rs, const NvnShader *s,
                                      DkStage st, uint32_t ns, uint32_t bank)
{
    switch (bank) {
    case 0:
        return c0_stage(cb, rs, st, ns);
    case O2N_PACK_CBUF_OWN:
        return (DkBufExtents){s->c1_gpu, s->c1_size};
    case O2N_PACK_CBUF_C2:
        return c2_stage(cb, rs, st, ns);
    case O2N_PACK_CBUF_PUSH:
        return push_stage(cb, rs, st);
    }
    return (DkBufExtents){0, 0};
}

/* A shader's bindings on their way to deko3d. */
typedef struct {
    DkCmdBuf cb;
    NvnReplayState *rs;
    StageBinds *w; /* gathered here, NULL: each sent at once (compute) */
    NvnShader *s;
    DkStage st;
    uint32_t ns;   /* the same stage as NVN counts them */
    uint32_t qi;   /* the queue gpu_marks notes textures for */
} StageJob;

/* A buffer slot of the game's, no larger than the GPU takes. */
static inline DkBufExtents game_buffer(const uint64_t slot[2], uint32_t most)
{
    return (DkBufExtents){slot[0], slot[1] < most ? (uint32_t)slot[1] : most};
}

static inline void emit_cbufs(const StageJob *j)
{
    const NvnBind *const end = j->s->cbuf + j->s->ncbuf;
    for (const NvnBind *b = j->s->cbuf; b < end; b++) {
        /* The slot is the bank the original code reads (nvn_pack.h): from
           O2N_PACK_CBUF_GAME on a uniform buffer of the game's, else one of
           the driver's, which we keep. */
        const uint32_t bank = b->slot;
        const bool game = bank - O2N_PACK_CBUF_GAME < 16;
        const DkBufExtents e =
            game ? game_buffer(j->rs->bound.ubo[j->ns][bank - O2N_PACK_CBUF_GAME], 0x10000)
                 : stage_bank(j->cb, j->rs, j->s, j->st, j->ns, bank);
        if (!e.addr || !e.size) {
            if (bank) {
                unbound_cbuf_log(j->s, bank);
            }
            continue;
        }
        if (game) {
            note_uncached_buf(e.addr, 3, "uniform");
        }
        bind_ubo(j->cb, j->w, j->st, b->binding, e);
        if (!b->binding) {
            /* No pack does that: the support buffer's place is taken. */
            j->rs->own.support_sent &= (uint8_t)~(1u << j->st);
        }
    }
}

/* The storage bindings of raw global memory (nvn_pack.h). */
static inline bool sbuf_is_raw(uint32_t slot)
{
    return slot >= O2N_PACK_SBUF_POOLS && slot <= O2N_PACK_SBUF_RAW2;
}

static SELDOM void emit_raw(const StageJob *j, const NvnBind *b)
{
    bool two = false;
    for (uint32_t i = 0; i < j->s->nsbuf; i++) {
        two |= j->s->sbuf[i].slot == O2N_PACK_SBUF_RAW2;
    }
    const DkBufExtents e = raw_stage(j->cb, b->slot, two);
    if (e.addr && e.size) {
        bind_sbuf(j->cb, j->w, j->st, b->binding, e);
    }
    /* 8 notes a run, 300 frames apart or more. */
    static uint32_t left = 8;
    static uint64_t next;
    if (b->slot == O2N_PACK_SBUF_POOLS && g_o2n_gfx.diagnostics && left &&
        g_presents_seen >= next) {
        left--;
        next = g_presents_seen + 300;
        raw_note(j->rs, j->s, j->ns);
    }
}

static SELDOM void unbound_sbuf_log(const NvnShader *s, uint32_t slot, bool uniform,
                                    const DkBufExtents *e)
{
    g_unbound_sbuf++;
    O2N_INFO("NVN: %s slot %u, which shader %016lx (deko3d stage %u) reads, has %s from the game "
             "(size %lu)",
             uniform ? "uniform" : "storage", slot, LU(s->key), s->dk_stage,
             e->addr ? "a buffer of size 0" : "no buffer", LU(e->size));
}

/* False: a storage buffer has neither the game's buffer nor the stand-in, so
   the draw or dispatch must not run (sbuf_skip). */
static inline bool emit_sbufs(const StageJob *j)
{
    NvnShader *const s = j->s;
    const NvnBind *const end = s->sbuf + s->nsbuf;
    bool all = true;
    for (const NvnBind *b = s->sbuf; b < end; b++) {
        if (sbuf_is_raw(b->slot)) {
            emit_raw(j, b);
            continue;
        }
        /* A game slot, or a uniform buffer the shader reads through global
           memory (nvn_pack.h O2N_PACK_SBUF_FROM_UBO). */
        const uint32_t slot = b->slot & 15u, from = b->slot - slot;
        const bool uniform = from == O2N_PACK_SBUF_FROM_UBO;
        if (from && !uniform) {
            continue; /* O2N_SBUF_NONE */
        }
        DkBufExtents e = game_buffer(
            (uniform ? j->rs->bound.ubo : j->rs->bound.ssbo)[j->ns][slot], UINT32_MAX);
        /* An address with size 0 is bound like any other: code for the
           Switch 2 does not look at the size either. */
        if ((!e.addr || !e.size) && g_unbound_sbuf < UNBOUND_LOGGED) {
            unbound_sbuf_log(s, slot, uniform, &e);
        }
        if (!e.addr) {
            /* Shaders often touch an unbound slot only if their constants
               say so: a block of zeros takes its place. */
            e = (DkBufExtents){standin_block(), STANDIN_SIZE};
        }
        if (!e.addr) {
            all = false;
            continue;
        }
        /* The address goes out as the game gave it, aligned or not: the
           translated code counts its offsets from there, those it knows and
           those it finds in bank 0's table (c0_stage). (Packs from before
           the latter rule round such an access down to 16 bytes:
           third_party/ryujinx-shader/README.md.) */
        const int pool = g_o2n_gfx.diagnostics ? note_pool(e.addr) : 0;
        if (pool > 0) {
            /* Atomics on storage buffers run in the GPU's L2. */
            note_uncached((uint32_t)pool, s->key ^ (uint64_t)b->binding << 40,
                          "storage binding %u of shader %016lx at 0x%lx", b->binding, LU(s->key),
                          LU(e.addr));
        }
        bind_sbuf(j->cb, j->w, j->st, b->binding, e);
    }
    return all;
}

/* The handle a shader puts together from words of bank 2 (nvn_pack.h
   O2N_PACK_C2_*): a texture word alone, or with a sampler from elsewhere. */
static inline uint32_t c2_handle(const NvnReplayState *rs, uint32_t ns, const NvnC2Tex *t)
{
    const uint32_t tex = c2_word(rs, ns, t->tex);
    switch (t->kind) {
    case O2N_PACK_C2_SAMPLER:
        return tex | c2_word(rs, ns, t->samp);
    case O2N_PACK_C2_SAMP_ID:
        return tex | c2_word(rs, ns, t->samp) << 20;
    case O2N_PACK_C2_SAMP_IMM:
        return tex | (uint32_t)t->samp << 20;
    default:
        return tex;
    }
}

/* What is noted of a texture or image binding before it goes out. slot: the
   game's, or 0x100 and a word of bank 2. */
static inline void handle_note(const StageJob *j, uint32_t binding, uint32_t slot, uint32_t h,
                               bool image)
{
    if (g_o2n_gfx.diagnostics) {
        tex0_check(j->rs, j->s, binding, slot, h, image);
        if (!image) {
            note_pitch(j->rs, j->s, binding, h);
        }
    }
    mk_tex(j->qi, !j->w, h, image);
}

static inline void emit_handles(const StageJob *j)
{
    NvnShader *const s = j->s;
    for (uint32_t i = 0; i < s->ntex; i++) {
        const NvnBind b = s->tex[i];
        const DkResHandle h = tex_handle(j->rs, j->ns, b.slot);
        handle_note(j, b.binding, b.slot, (uint32_t)h, false);
        bind_tex(j->cb, j->w, j->st, b.binding, h);
    }
    for (uint32_t i = 0; i < s->nc2tex; i++) {
        const NvnC2Tex *const t = &s->c2tex[i];
        const uint32_t h = c2_handle(j->rs, j->ns, t);
        handle_note(j, t->binding, 0x100u | t->tex, h, false);
        bind_tex(j->cb, j->w, j->st, t->binding, h);
    }
    for (uint32_t i = 0; i < s->nimg; i++) {
        const NvnBind b = s->img[i];
        const DkResHandle h = (DkResHandle)j->rs->bound.img[j->ns][b.slot & 7];
        if (h && g_img_notes < IMG_NOTES_MAX) {
            note_image(s, i, h);
        }
        handle_note(j, b.binding, b.slot, (uint32_t)h, true);
        bind_img(j->cb, j->w, j->st, b.binding, h);
    }
}

/* The support buffer has binding 0 of every shader to itself. */
static DkBufExtents support_extents(void)
{
    return (DkBufExtents){dkMemBlockGetGpuAddr(g_support), SUPPORT_SIZE};
}

/* All a dispatch needs, each time: it may run on another queue than the last
   one. cb is the queue's command buffer, or the big-scratch queue's with qi
   NVN_MAX_QUEUES (big_dispatch, which sets g_cs_owner itself). */
static void emit_compute(DkCmdBuf cb, NvnReplayState *rs, uint32_t qi)
{
    if (qi < NVN_MAX_QUEUES) {
        g_cs_owner = qi;
        if (g_mk_want) {
            g_mk_cur[qi][1] = (MkTex){0};
        }
    }
    rs->sbuf_missing &= (uint8_t)~NVN_DIRTY_COMPUTE;
    const StageJob j = {.cb = cb,
                        .rs = rs,
                        .s = prog_stage_shader(rs->prog.compute, DkStage_Compute),
                        .st = DkStage_Compute,
                        .ns = NVN_STAGE_COMPUTE,
                        .qi = qi};
    if (!j.s) {
        return;
    }
    if (g_support) {
        bind_ubo(cb, NULL, DkStage_Compute, 0, support_extents());
    }
    emit_cbufs(&j);
    if (!emit_sbufs(&j)) {
        rs->sbuf_missing |= NVN_DIRTY_COMPUTE;
    }
    emit_handles(&j);
}

/* Before a draw of queue qi: the stages in prog.dirty, which a bind or another
   program touched; the GPU still has the rest. draw_ready ran before and
   put each stage's shader into prog.shader. */
static void emit_graphics(DkCmdBuf cb, NvnReplayState *rs, uint32_t qi)
{
    uint32_t todo = rs->prog.dirty;
    rs->prog.dirty = 0;
    if (g_mk_want) { /* gpu_marks lists all textures of each draw */
        todo = (1u << DkStage_MaxGraphics) - 1u;
        g_mk_cur[qi][0] = (MkTex){0};
    }
    /* New raw tables: also the stages that read the old ones. Refreshed here,
       ahead of all, so every stage gets the same build. */
    if (rs->prog.raw && raw_refresh(cb) && rs->prog.raw_seen != g_raw_built) {
        rs->prog.raw_seen = g_raw_built;
        todo |= rs->prog.raw;
    }
    g_cs_owner = qi;
    rs->prog.no_sbuf &= (uint8_t)~todo;
    for (; todo; todo &= todo - 1) {
        const DkStage st = (DkStage)__builtin_ctz(todo);
        const uint8_t bit = (uint8_t)(1u << st);
        if (!rs->prog.shader[st]) {
            continue;
        }
        StageBinds w;
        w.ubo_m = w.sbuf_m = w.tex_m = w.img_m = 0;
        const StageJob j = {cb, rs, &w, rs->prog.shader[st], st, k_nvn_stage[st], qi};
        /* Once a submit has bound the support buffer, it stays: its viewport
           fields change through the 3D engine, not with a bind. */
        if (g_support && !(rs->own.support_sent & bit)) {
            rs->own.support_sent |= bit;
            bind_ubo(cb, &w, st, 0, support_extents());
        }
        emit_cbufs(&j);
        if (!emit_sbufs(&j)) {
            rs->prog.no_sbuf |= bit;
        }
        emit_handles(&j);
        bc_send(cb, st, &w);
    }
    rs->sbuf_missing = (uint8_t)((rs->sbuf_missing & ~NVN_DIRTY_GFX) |
                                 (rs->prog.no_sbuf ? NVN_DIRTY_GFX : 0));
}

static void flush_bindings(NvnQueueHost *q, bool compute)
{
    NvnReplayState *rs = &q->rs;
    const uint32_t qi = queue_index(q);
    if (compute) {
        rs->dirty &= ~NVN_DIRTY_COMPUTE;
        g_cs_last_q = qi;
        g_cs_last_round = g_cs_round;
        emit_compute(q->cb, rs, qi);
    } else {
        rs->dirty &= ~NVN_DIRTY_GFX;
        emit_graphics(q->cb, rs, qi);
    }
}

/* --- the big-scratch queue ---------------------------------------------------------------
 *
 * The game's queues have limited scratch: g_queue_scratch on the first,
 * SMALL_SCRATCH_PER_WARP on the rest. Compute shaders above that go to extra
 * compute queues, which are created on demand. There is one for each tier:
 * up to BIG_SCRATCH_MID per warp (it takes 8 MiB), and up to BIG_SCRATCH_MAX
 * (128 MiB).
 *
 * These sizes are enough for one SM. When a shader asks for more per warp
 * than the queue was made for, deko3d uses fewer SMs (gpu_compute.cpp
 * bindShader calls it "throttled"), as long as scratch x warps of one SM fits
 * the queue. With the two SMs of this GPU that halves the memory, and the
 * dispatch runs on one of them. Scratch also exists on queues without
 * graphics (queue_workbuf.cpp: hasGraphics || hasCompute). The queue is sized
 * by its tier's limit and not by the shader at hand, since growing it later
 * would need a second one while fences of the first are still waited for. It
 * is destroyed once nothing uses it (big_idle).
 *
 * To stay in order, a dispatch has two fences around it: it waits for what
 * the game queue sent so far, and what the game queue sends next waits for
 * it. The pair belongs to the game queue. deko3d reads a fence only when the
 * waiting submit is processed, so a pair used by all queues could by then
 * stand for a newer dispatch of another queue, and if that one waits for
 * something after this wait, neither would ever run. */
#define BIG_SLICES 16u
#define BIG_SLICE (16u << 10) /* a dispatch's commands, all its bindings too */
#define BIG_CMDMEM (BIG_SLICES * BIG_SLICE)
#define BIG_IDLE_PRESENTS 600u /* presents without a dispatch until a queue goes */

typedef struct {
    uint32_t limit; /* the most scratch per warp it is for */
    bool failed;    /* given up: its dispatches are skipped */
    DkQueue q;
    DkCmdBuf cb;
    DkMemBlock mem;
    DkFence before[NVN_MAX_QUEUES], done[NVN_MAX_QUEUES];
    /* The command memory goes round in slices, each free again after its
       dispatch: the service thread waits only with BIG_SLICES of them in
       flight, and never for the one it just sent. */
    uint32_t next_slice;
    bool slice_armed[BIG_SLICES];
    DkFence slice_done[BIG_SLICES];
    uint64_t dispatches, last_present; /* so far; g_presents_seen at the last */
    uint32_t released;
} BigQueue;

static BigQueue g_big[2] = {{.limit = BIG_SCRATCH_MID}, {.limit = BIG_SCRATCH_MAX}};

/* A guard caught deko3d in the middle of something: nothing of the queue can
   be trusted, or waited for, any more. It is leaked. */
static void big_abandon(BigQueue *b)
{
    b->failed = true;
    b->q = NULL;
    b->cb = NULL;
    b->mem = NULL;
}

/* Gives back an idle queue with its memory; the next dispatch makes a new
   one. No game queue can still wait for its fences: such waits were sent,
   and passed, hundreds of presents ago. False: it went wrong. */
static bool big_release(BigQueue *b)
{
    NvnGuard guard;
    if (GUARD_TRY(&guard)) {
        guard_log("the end of a queue for big scratch");
        big_abandon(b);
        return false;
    }
    dkQueueWaitIdle(b->q); /* deko3d still has its last submit */
    queue_drop(&b->q, &b->cb);
    block_free(&b->mem); /* the commands were in it */
    GUARD_END(&guard);
    /* The next queue starts with free slices. */
    b->next_slice = 0;
    memset(b->slice_armed, 0, sizeof(b->slice_armed));
    b->released++;
    O2N_INFO("NVN: no dispatch in %u presents: the big-scratch queue (up to 0x%x per warp) is "
             "given back after %lu dispatches (%u times so far)",
             BIG_IDLE_PRESENTS, b->limit, LU(b->dispatches), b->released);
    return true;
}

/* At a present: gives the queues back that had nothing to do for long. */
static void big_idle(uint64_t presents)
{
    uint32_t freed = 0;
    for (uint32_t i = 0; i < 2; i++) {
        BigQueue *const b = &g_big[i];
        if (b->q && !b->failed && presents >= b->last_present + BIG_IDLE_PRESENTS) {
            freed += big_release(b);
        }
    }
    if (freed) {
        o2n_gpu_arena_trim();
    }
}

static void big_fini(void)
{
    for (BigQueue *b = g_big; b < g_big + 2; b++) {
        if (b->q) {
            dkQueueWaitIdle(b->q);
        }
        queue_drop(&b->q, &b->cb);
        block_free(&b->mem);
        *b = (BigQueue){.limit = b->limit};
    }
}

/* Whether the GPU faulted on b: its done fences may then never come, and a
   game queue that waits for one stands still. A fault shows some time after
   the submit that caused it, so this is asked before and after each
   dispatch; from the first one on, dispatches are skipped. */
static bool big_faulted(BigQueue *b, const NvnShader *cs, const char *when)
{
    const bool fault = b->q && (dkQueueIsInErrorState(b->q) || gpu_channel_signalled(b->q));
    if (fault) {
        O2N_ERR("NVN: a GPU fault: the big-scratch queue (up to 0x%x) is in its error state, seen "
                "with compute shader %016lx %s, after %lu dispatches there. It gets no more of them",
                b->limit, LU(cs->key), when, LU(b->dispatches));
        gpu_channel_log("the big-scratch queue", b->q);
        b->failed = true;
    }
    return fault;
}

/* The scratch for each warp a queue of tier b is made with. deko3d takes it x
   warps per SM x SMs, so it is an SM's share of the limit (make_device has
   the GPU's numbers; 2 x 128 are the Switch 1's). *mib: all of it. */
static uint32_t big_scratch(const BigQueue *b, uint32_t *mib)
{
    const uint32_t sms = g_gpu_sms ? g_gpu_sms : 2, warps = g_gpu_warps ? g_gpu_warps : 128;
    const uint32_t unit = DK_PER_WARP_SCRATCH_MEM_ALIGNMENT;
    const uint32_t share = (b->limit + sms - 1) / sms;
    const uint32_t each = (share + unit - 1) / unit * unit;
    *mib = (uint32_t)((uint64_t)each * warps * sms >> 20);
    return each;
}

/* Makes sure b has its queue, for compute shader cs. False: it has none, and
   its dispatches are skipped. */
static bool big_ready(BigQueue *b, const NvnShader *cs)
{
    if (b->q || b->failed) {
        return !b->failed;
    }
    /* Without a queue it has no memory either (big_release, big_abandon). */
    DkCmdBufMaker recorder;
    DkQueueMaker want;
    uint32_t mib;
    dkCmdBufMakerDefaults(&recorder, g_nvn.dev);
    dkQueueMakerDefaults(&want, g_nvn.dev);
    want.perWarpScratchMemorySize = big_scratch(b, &mib);
    want.flags = DkQueueFlags_Compute | DkQueueFlags_MediumPrio;
    b->mem = queue_mem(BIG_CMDMEM, 0);
    b->cb = b->mem ? dkCmdBufCreate(&recorder) : NULL;
    const int32_t tier = (int32_t)(b - g_big);
    if (b->cb) {
        g_side_tier = tier; /* where side_alloc puts its scratch */
        b->q = queue_try(&want, "dkQueueCreate (big-scratch queue)");
        g_side_tier = -1;
    }
    if (!b->q) {
        b->failed = true;
        O2N_ERR("NVN: no big-scratch queue for up to 0x%x per warp (about %u MiB) could be made: "
                "compute shader %016lx and all others of its tier are not dispatched",
                b->limit, mib, LU(cs->key));
        return false;
    }
    O2N_INFO("NVN: compute shader %016lx needs 0x%x of scratch per warp: made the big-scratch queue "
             "for up to 0x%x per warp (about %u MiB, %s). Its dispatches run on one SM. The GPU "
             "arena has %lu MiB",
             LU(cs->key), cs->scratch, b->limit, mib,
             g_side[tier].size ? "in the side range (goes back with the release)"
                               : "in the GPU arena",
             LU(g_arena_size >> 20));
    return true;
}

/* The commands of a dispatch of cs for game queue qi in slice s, sent. In a
   guard of the caller's. */
static void big_send(BigQueue *b, uint32_t s, NvnReplayState *rs, uint32_t qi,
                     const NvnShader *cs, const uint32_t groups[3])
{
    DkCmdBuf cb = b->cb;
    dkCmdBufClear(cb);
    dkCmdBufAddMemory(cb, b->mem, s * BIG_SLICE, BIG_SLICE);
    const uint64_t *const tex = rs->bound.tex_pool; /* address, count */
    const uint64_t *const samp = rs->bound.samp_pool;
    dkCmdBufWaitFence(cb, &b->before[qi]);
    if (tex[0]) {
        dkCmdBufBindImageDescriptorSet(cb, tex[0], (uint32_t)tex[1]);
    }
    if (samp[0]) {
        dkCmdBufBindSamplerDescriptorSet(cb, samp[0], (uint32_t)samp[1]);
    }
    const DkShader *shader = &cs->shader;
    dkCmdBufBindShaders(cb, DkStageFlag_Compute, &shader, 1);
    g_cs_owner = qi;
    emit_compute(cb, rs, NVN_MAX_QUEUES);
    g_cs_last_q = ~0u; /* no game queue has these bindings */
    dkCmdBufDispatchCompute(cb, groups[0], groups[1], groups[2]);
    dkCmdBufBarrier(cb, DkBarrier_Primitives, 0); /* the fences need it: compute_wait */
    dkCmdBufSignalFence(cb, &b->done[qi], true);
    dkCmdBufSignalFence(cb, &b->slice_done[s], false);
    dkQueueSubmitCommands(b->q, dkCmdBufFinishList(cb));
    dkQueueFlush(b->q);
}

/* The next command slice of b, once the GPU is past its last use. */
static uint32_t big_slice(BigQueue *b)
{
    const uint32_t s = b->next_slice;
    if (b->slice_armed[s]) {
        dkFenceWait(&b->slice_done[s], -1);
        b->slice_armed[s] = false;
    }
    b->next_slice = s + 1 < BIG_SLICES ? s + 1 : 0;
    return s;
}

/* Records and sends the dispatch. deko3d can refuse the recording (this
   command buffer has no cbAddMem for a slice that is full) or the submit,
   where it checks the scratch of the shader bound (gpu_compute.cpp
   bindShader). False: the GPU does not get it, or failed with it. */
static bool big_sent(BigQueue *b, uint32_t s, NvnQueueHost *q, const NvnShader *cs,
                     const uint32_t groups[3])
{
    NvnGuard guard;
    if (GUARD_TRY(&guard)) {
        guard_log("compute work with big scratch");
        if (b->q && dkQueueIsInErrorState(b->q)) {
            gpu_channel_log("the big-scratch queue", b->q);
        }
        big_abandon(b);
        return false;
    }
    big_send(b, s, &q->rs, queue_index(q), cs, groups);
    GUARD_END(&guard);
    b->slice_armed[s] = true;
    return !big_faulted(b, cs, "just submitted");
}

/* Dispatches cs, which q has too little scratch for, on a big-scratch queue
   with q's bindings. False: skipped. */
static bool big_dispatch(NvnQueueHost *q, const NvnShader *cs, const uint32_t groups[3])
{
    BigQueue *const b = &g_big[cs->scratch > BIG_SCRATCH_MID];
    if (!big_ready(b, cs) || big_faulted(b, cs, "before its dispatch")) {
        return false;
    }
    const uint32_t qi = queue_index(q), s = big_slice(b);
    /* What q recorded so far goes first. */
    dkCmdBufSignalFence(q->cb, &b->before[qi], true);
    ring_submit(q);
    const bool sent = big_sent(b, s, q, cs, groups);
    ring_begin(q);
    if (!sent) {
        return false;
    }
    /* What follows on q comes after the dispatch, and reads what it wrote from
       memory. */
    dkCmdBufWaitFence(q->cb, &b->done[qi]);
    dkCmdBufBarrier(q->cb, (g_l2_wait & 1) ? DkBarrier_Full : DkBarrier_None,
                    DkInvalidateFlags_L2Cache | DkInvalidateFlags_Shader | DkInvalidateFlags_Image);
    b->last_present = g_presents_seen;
    if (b->dispatches++ < 4) {
        O2N_INFO("NVN: queue %u: %ux%ux%u groups of compute shader %016lx went to the big-scratch "
                 "queue",
                 qi + 1, groups[0], groups[1], groups[2], LU(cs->key));
    }
    return true;
}

/* The present gate (o2n/pgate.h): the control of its k, fed with the shown
   frames' timing (pgate_note); submits of frames it did not show, and the
   records their replay left out; shown frames by group size since the last
   summary. */
static O2nPgateCtl g_pg_ctl;
static bool g_pg_ctl_up;
static uint64_t g_pg_unshown, g_pg_dropped;
static uint64_t g_pg_groups[O2N_PGATE_KMAX + 1];

/* The scene GPU time given to the game (nvn.c g_sgt_*), since the last frame
   pacing summary: shown frames timed for it, their GPU time in total and at
   most, hitches left out. reads0: the game's reads at that summary. */
static struct {
    uint64_t n, sum_us, max_us, hitches, late, rest_us, full, reads0;
    bool logged;
} g_sgt;

/* The frame rate the resolution controller works towards: the limit, unless
   the present gate shows fewer. At a limit of 60 with 1 frame in 2 shown it
   is 30: no point in a smaller scene for frames nobody sees. */
static uint32_t sgt_fps_now(void)
{
    const uint32_t limit = g_nvn_gpu_time.fps, k = __atomic_load_n(&g_nvn_gate.k, __ATOMIC_RELAXED);
    const uint32_t shown = k > 1 ? 60u / k : limit;
    return limit > shown ? shown : limit;
}

/* The timers and counters of the frame pacing summary, which come later in
   the file: a queue's draws, dispatches, binds, barriers and copies, */
static void fp_bind(NvnQueueHost *q, const RecRenderTargets *r, uint32_t n, bool has_depth);
static void fp_count(const NvnQueueHost *q, bool barrier, uint32_t bits);
static void fp_dispatch(NvnQueueHost *q, uint64_t key, const uint32_t groups[3]);
static void fp_draw(NvnQueueHost *q);
static void fp_note(NvnQueueHost *q, bool copy);
/* and the compute work of queues that do not present. */
static void oq_big(void);
static void oq_end(NvnQueueHost *q);
static bool oq_start(NvnQueueHost *q, uint64_t key);

/* --- draws and program binds -------------------------------------------------- */

/* A pass-through geometry shader (O2N_PACK_GS_PASSTHROUGH) hands on only
   those attributes that its pack build saw go from the stage before it to a
   pixel shader. If the game pairs shaders in a way the extraction did not
   see in one container, the pixel shader may read more, and gets undefined
   values. Nothing to be done about it here; each such geometry shader is
   logged once. */
static SELDOM void gs_short_check(const NvnReplayState *rs, NvnShader *gs)
{
    static uint32_t told;
    const NvnShader *before = rs->prog.shader[DkStage_TessEval];
    before = before ? before : rs->prog.shader[DkStage_Vertex];
    const NvnShader *ps = rs->prog.shader[DkStage_Fragment];
    const uint32_t lost = before && ps ? before->attr_out & ps->attr_in & ~gs->attr_out : 0;
    if (!lost) {
        return;
    }
    gs->gs_short = 1;
    if (++told <= 8) {
        O2N_ERR("NVN: pass-through geometry shader %016lx passes attributes 0x%x only; shader "
                "%016lx writes and pixel shader %016lx reads 0x%x more, undefined now (not in the "
                "extraction's programs.tsv)%s",
                (unsigned long)gs->key, gs->attr_out, (unsigned long)before->key,
                (unsigned long)ps->key, lost, told == 8 ? " (later ones are not logged)" : "");
    }
}

/* The key of program slot prog's shader for a deko3d stage, 0 for none.
   Also for a program that did not load to its end. */
static uint64_t stage_key(uint32_t prog, uint32_t dk_stage)
{
    const NvnProgHost *p = nvn_prog_host(prog);
    for (uint32_t i = 0; p && i < p->n; i++) {
        const NvnShader *s = p->sh[i];
        if (s && s->dk_stage == dk_stage) {
            return s->key;
        }
    }
    return 0;
}

/* gpu_marks (o2n/gfx.h): the GPU writes a timestamp to a ring before each
   draw and dispatch of every queue, once all work before it is done, and
   the CPU keeps what that draw or dispatch was. After a GPU fault the last
   mark passed tells the failed work: what comes after it. */
#define MK_N 8192u
#define MK_ARGS 5u /* words of an indirect draw's arguments */

struct MkSlot {
    uint64_t rec;         /* its record */
    uint64_t a, b, g;     /* vertex, pixel and geometry shader; dispatch: 0, the shader, 0 */
    uint64_t ind;         /* where an indirect one's arguments are, else 0 */
    uint32_t count, inst; /* a direct draw's vertices or indices, and instances */
    uint64_t pool;        /* the texture pool, */
    uint32_t npool;       /* and the ids in it */
    uint8_t q;
    uint8_t at;           /* not 0: a step of the present, not a draw (k_mk_at) */
    MkTex t;
};

static struct {
    bool on, failed;
    uint32_t next;    /* marks made */
    struct MkSlot *w; /* MK_N of them, made with the ring */
    /* The ring, as deko3d's counter reports. */
    DkMemBlock mb;
    volatile ProgSlot *cpu;
    DkGpuAddr gpu;
    /* Indirect arguments, copied by the GPU right before it uses them, 8
       words a mark. Cached by neither side: the copy can be read even when
       the GPU hangs right behind it. */
    volatile uint32_t (*acpu)[8];
    DkGpuAddr agpu;
    DkMemBlock amb;
} g_mk;

/* MkSlot.at: marks around what the present itself draws, the copy of the
   game's picture and then the strip, probes and dump. */
static const char *const k_mk_at[] = {
    "", /* a draw or dispatch */
    "before the present's copy",
    "once the picture is copied (and the status strip, probes and screen dump are still to come)",
    "after the present's own work",
};

/* gpu_marks; mk_init takes the wish back if there is no memory. */
void o2n_nvn_set_marks(bool wanted)
{
    g_mk.on = g_mk_want = wanted;
}

/* Where both sides find a block's memory; false without a block. */
static bool mem_open(DkMemBlock mb, DkGpuAddr *gpu, void **cpu)
{
    if (!mb) {
        return false;
    }
    *gpu = dkMemBlockGetGpuAddr(mb);
    *cpu = dkMemBlockGetCpuAddr(mb);
    return true;
}

/* The memory of the marks, with the first one. */
static SELDOM bool mk_init(void)
{
    const uint32_t cpu_reads = DkMemBlockFlags_CpuUncached;
    void *ring, *args;
    g_mk.w = calloc(MK_N, sizeof(*g_mk.w));
    if (g_mk.w) {
        g_mk.mb = queue_mem(MK_N * sizeof(ProgSlot), cpu_reads | DkMemBlockFlags_GpuCached);
    }
    if (!mem_open(g_mk.mb, &g_mk.gpu, &ring)) {
        g_mk_want = false;
        g_mk.failed = true;
        O2N_ERR("NVN: gpu_marks is off, as there is no memory for the marks");
        free(g_mk.w);
        g_mk.w = NULL;
        return false;
    }
    g_mk.cpu = memset(ring, 0, MK_N * sizeof(ProgSlot));
    /* Without this one the marks do, but for the arguments the GPU found. */
    g_mk.amb = queue_mem(MK_N * sizeof(*g_mk.acpu), cpu_reads | DkMemBlockFlags_GpuUncached);
    if (mem_open(g_mk.amb, &g_mk.agpu, &args)) {
        g_mk.acpu = args;
    }
    O2N_INFO("NVN: gpu_marks: from now on the GPU finishes all earlier work before each draw and "
             "dispatch and writes a timestamp, in a ring of %u. After a GPU fault the report names "
             "the last mark it passed and the textures of the draw behind it",
             MK_N);
    return true;
}

static SELDOM void mk_make(NvnQueueHost *q, bool compute)
{
    if (!g_mk.cpu && !mk_init()) {
        return;
    }
    const NvnReplayState *rs = &q->rs;
    const uint32_t qi = queue_index(q), k = g_mk.next++ % MK_N;
    struct MkSlot *m = &g_mk.w[k];
    *m = (struct MkSlot){
        .rec = g_rec_index,
        .q = (uint8_t)qi,
        .pool = rs->bound.tex_pool[0],
        .npool = rs->bound.tex_pool[1] < UINT32_MAX ? (uint32_t)rs->bound.tex_pool[1] : UINT32_MAX,
        .t = g_mk_cur[qi][compute],
    };
    if (compute) {
        m->b = stage_key(rs->prog.compute, DkStage_Compute);
    } else {
        m->a = stage_key(rs->prog.gfx[DkStage_Vertex], DkStage_Vertex);
        m->b = stage_key(rs->prog.gfx[DkStage_Fragment], DkStage_Fragment);
        m->g = stage_key(rs->prog.gfx[DkStage_Geometry], DkStage_Geometry);
    }
    g_mk.cpu[k].ts = 0; /* from a round of the ring ago */
    /* The barrier makes a passed mark mean that all draws before it are
       done and the one after it has not begun. */
    dkCmdBufBarrier(q->cb, DkBarrier_Primitives, 0);
    dkCmdBufReportCounter(q->cb, DkCounter_Timestamp, g_mk.gpu + (uint64_t)k * sizeof(ProgSlot));
}

/* Before a draw or dispatch on q. */
static inline void mk_mark(NvnQueueHost *q, bool compute)
{
    if (g_mk.on && !g_mk.failed) {
        mk_make(q, compute);
    }
}

/* The newest mark, NULL without any. */
static inline struct MkSlot *mk_newest(void)
{
    return g_mk.w && g_mk.next ? &g_mk.w[(g_mk.next - 1) % MK_N] : NULL;
}

/* A mark at a step of the present (k_mk_at). */
static void mk_present(NvnQueueHost *q, uint8_t at)
{
    const uint32_t before = g_mk.next;
    mk_mark(q, false);
    if (g_mk.next != before) {
        mk_newest()->at = at;
    }
}

/* The newest mark is of indirect work with its arguments at addr. The copy
   for the report reads all ones until the GPU has made it. */
static void mk_indirect(NvnQueueHost *q, uint64_t addr)
{
    struct MkSlot *m = mk_newest();
    if (!m) {
        return;
    }
    m->ind = addr;
    if (g_mk.agpu) {
        const size_t k = (size_t)(m - g_mk.w);
        for (uint32_t i = 0; i < MK_ARGS; i++) {
            g_mk.acpu[k][i] = ~0u;
        }
        dkCmdBufCopyBuffer(q->cb, addr, g_mk.agpu + k * sizeof(*g_mk.acpu), MK_ARGS * 4);
    }
}

/* The newest mark is of a direct draw. */
static inline void mk_counts(uint32_t count, uint32_t inst)
{
    struct MkSlot *m = mk_newest();
    if (m) {
        m->count = count;
        m->inst = inst;
    }
}

/* The arguments of mark s's indirect work, at m->ind: what memory has now,
   then what the GPU found. */
static void mk_args_lines(const struct MkSlot *m, uint32_t s)
{
    _Static_assert(MK_ARGS == 5, "both lines name five words");
    uint32_t a[MK_ARGS];
    const uint8_t *now = gpu_cpu_any(m->ind, sizeof(a));
    if (now) {
        armDCacheFlush((void *)(uintptr_t)now, sizeof(a));
        memcpy(a, now, sizeof(a));
        O2N_ERR("NVN: gpu_marks:   now 0x%lx has these arguments for it: %x %x %x %x %x",
                LU(m->ind), a[0], a[1], a[2], a[3], a[4]);
    } else {
        O2N_ERR("NVN: gpu_marks:   no CPU address for its arguments, 0x%lx", LU(m->ind));
    }
    if (!g_mk.acpu) {
        return;
    }
    uint32_t unwritten = 0; /* words still as mk_indirect left them */
    for (uint32_t i = 0; i < MK_ARGS; i++) {
        a[i] = g_mk.acpu[s % MK_N][i];
        unwritten += a[i] == ~0u;
    }
    O2N_ERR("NVN: gpu_marks:   and just before it began the GPU read %x %x %x %x %x%s",
            a[0], a[1], a[2], a[3], a[4],
            unwritten == MK_ARGS ? " (all ones: not copied)" : "");
}

/* One mark in a fault report; what: passed or not. */
static void mk_line(const char *what, uint32_t s)
{
    const struct MkSlot *m = &g_mk.w[s % MK_N];
    const uint32_t queue = m->q + 1u;
    if (m->at) {
        O2N_ERR("NVN: gpu_marks: %s mark: %u, %s (on queue %u, record %lu came before it)", what, s,
                k_mk_at[m->at], queue, LU(m->rec));
        return;
    }
    char geometry[40] = "";
    if (m->g) {
        o2n_snprintf(geometry, sizeof(geometry), ", geometry %016lx", LU(m->g));
    }
    O2N_ERR("NVN: gpu_marks: %s mark: %u; after it queue %u ran record %lu (%s %016lx "
            "%016lx%s; %u x %u)",
            what, s, queue, LU(m->rec), m->a ? "draw" : "dispatch", LU(m->a), LU(m->b), geometry,
            m->count, m->inst);
    if (m->ind) {
        mk_args_lines(m, s);
    }
}

/* What the shaders behind mark s read: its textures and images, with their
   descriptors as they are now. */
static void mk_tex_lines(uint32_t s)
{
    const struct MkSlot *m = &g_mk.w[s % MK_N];
    const MkTex *t = &m->t;
    if (!t->total) {
        O2N_ERR("NVN: gpu_marks:   no textures or images are bound for it");
        return;
    }
    O2N_ERR("NVN: gpu_marks:   bound for it: %u texture(s) and image(s), from the pool at 0x%lx "
            "with %u ids",
            t->total, (unsigned long)m->pool, m->npool);
    for (uint32_t i = 0; i < t->n; i++) {
        const char *kind = t->img & (1u << i) ? "image" : "texture";
        const uint32_t h = t->h[i], id = h & 0xFFFFFu;
        const bool in_pool = m->pool && id < m->npool;
        const uint32_t *d =
            in_pool ? (const uint32_t *)gpu_cpu_any(m->pool + id * 32ull, 32) : NULL;
        if (d) {
            char why[64];
            snprintf(why, sizeof(why), "(%s handle 0x%08x)", kind, h);
            tic_log(m->q, id, d, why);
        } else {
            O2N_ERR("NVN: gpu_marks:   %s handle 0x%08x: descriptor %u %s", kind, h, id,
                    in_pool ? "cannot be read" : "is past the pool");
        }
    }
    if (t->total > t->n) {
        O2N_ERR("NVN: gpu_marks:   and %u more", t->total - t->n);
    }
}

/* *seq: the last mark the GPU passed, the one with the newest time. False
   when there is none. */
static bool mk_passed(uint32_t *seq)
{
    const uint32_t made = g_mk.next;
    if (!g_mk.cpu || !made) {
        return false;
    }
    uint64_t newest = 0;
    uint32_t at = 0;
    for (uint32_t k = 0; k < made && k < MK_N; k++) {
        const uint64_t ts = g_mk.cpu[k].ts;
        if (ts > newest) {
            newest = ts;
            at = k;
        }
    }
    const uint32_t last = made - 1;
    *seq = last - (last - at) % MK_N; /* MK_N divides 1 << 32 */
    return newest != 0;
}

/* For a GPU fault report: the last mark passed, what the work behind it
   reads, and up to 12 marks not passed. */
static void mk_report(void)
{
    const uint32_t made = g_mk.next;
    if (!g_mk.cpu || !made) {
        return;
    }
    uint32_t s;
    if (!mk_passed(&s)) {
        O2N_ERR("NVN: gpu_marks: %u marks, and the GPU has come by none of them", made);
        return;
    }
    O2N_ERR("NVN: gpu_marks: of %u marks the GPU came past %u. What failed follows the last of "
            "these: most likely the draw or dispatch there, else something else up to the next "
            "mark",
            made, s + 1);
    mk_line("passed", s);
    if (!g_mk.w[s % MK_N].at) {
        mk_tex_lines(s);
    }
    for (uint32_t left = made - 1 - s, i = 1; i <= left && i <= 12; i++) {
        mk_line("not passed", s + i);
    }
}

/* Logs the first 8 draws whose vertex attributes come from a buffer slot
   without a buffer: the GPU fetches those from address 0. A set of
   attributes and buffers found good is not looked at again (vtx.ok). */
static uint32_t g_vtx_logged;
static void vtx_check(NvnQueueHost *q)
{
    NvnReplayState *rs = &q->rs;
    uint32_t bad = 0;
    for (uint32_t i = 0; i < rs->vtx.nattr && i < 32; i++) {
        const uint32_t w = rs->vtx.attr[i], slot = w & 31u;
        const bool fixed = w & 0x40u; /* a constant value, no fetch */
        if (!fixed && slot < 16 && !rs->vtx.addr[slot]) {
            bad |= 1u << i;
        }
    }
    if (!bad) {
        rs->vtx.ok = 1;
        return;
    }
    g_vtx_logged++;
    const uint32_t first = (uint32_t)__builtin_ctz(bad);
    O2N_ERR("NVN: queue %u record %lu: vertex shader %016lx draws with attributes 0x%x whose buffer "
            "slots have no buffer. The first is attribute %u, slot %u; %u attributes are bound, "
            "first %08x %08x %08x %08x",
            queue_index(q) + 1, (unsigned long)g_rec_index,
            (unsigned long)stage_key(rs->prog.gfx[DkStage_Vertex], DkStage_Vertex), bad, first,
            rs->vtx.attr[first] & 31u, rs->vtx.nattr, rs->vtx.attr[0], rs->vtx.attr[1],
            rs->vtx.attr[2], rs->vtx.attr[3]);
}

/* Counts a draw or dispatch left out because a shader's storage buffer has
   neither an address nor the stand-in. uam's code does not look at a
   buffer's size: the GPU would go to address 0, or to what the binding was
   before, and a fault there ends the channel. */
static SELDOM void sbuf_skip(NvnQueueHost *q, const char *what)
{
    static uint32_t n;
    q->skipped_draws++;
    if (n++ < 4) {
        O2N_ERR("NVN: a %s is left out: the game gave no address for a storage buffer that its "
                "shader reads, and the block to stand in for it is missing too (that makes %u; for "
                "the slot see the shader's lines above)",
                what, n);
    }
}

/* Finds the pool block or partial block that holds the size bytes at gpu.
   False: there is none, or the CPU does not have its memory. The walk, for
   when the index does not know, uses the range lists, which are the service
   thread's. */
static bool gpu_cpu_span(uint64_t gpu, uint64_t size, GpuCpuSpan *o)
{
    const NvnPoolHost *in;
    const int indexed = block_indexed(gpu, size, o, &in);
    if (indexed >= 0) {
        return indexed;
    }
    const uint32_t top = nvn_pools_top();
    for (const NvnPoolHost *h = g_nvn.pools; h < g_nvn.pools + top; h++) {
        if (!h->used || !h->cpu) {
            continue;
        }
        const bool whole = __atomic_load_n(&h->state, __ATOMIC_ACQUIRE) == 1;
        if (whole && gpu >= h->gpu && gpu - h->gpu + size <= h->size) {
            *o = (GpuCpuSpan){h->gpu, h->gpu + h->size, h->cpu};
            return true;
        }
        for (const NvnRange *r = h->part.list; r; r = r->next) {
            const uint64_t len = r->hi - r->lo;
            if (gpu >= r->gpu && gpu - r->gpu + size <= len) {
                *o = (GpuCpuSpan){r->gpu, r->gpu + len, h->cpu + r->lo};
                return true;
            }
        }
    }
    return false;
}

/* Looks at the graphics programs again, after a bind or after any program
   changed: every bound one must be loaded, one must have a vertex shader,
   and the queue enough scratch for all. Finds each stage's shader (prog.shader) and
   marks the stages whose bindings the GPU no longer has. */
static bool programs_ready(NvnQueueHost *q)
{
    NvnReplayState *rs = &q->rs;
    NvnShader *sh[DkStage_MaxGraphics];
    bool over = false;
    for (uint32_t st = 0; st < DkStage_MaxGraphics; st++) {
        const NvnProgHost *p = nvn_prog_host(rs->prog.gfx[st]);
        if (rs->prog.gfx[st] && (!p || p->state != 1)) {
            return false;
        }
        sh[st] = p ? prog_stage_shader(rs->prog.gfx[st], st) : NULL;
        over |= p && rs->prog.over[st];
    }
    if (!sh[DkStage_Vertex]) {
        return false;
    }
    if (over) {
        ONCE("NVN: queue %u: draws that need shader scratch beyond 0x%x a warp are left out here; "
             "the first queue alone has more, 0x%x",
             queue_index(q) + 1, q->scratch, g_queue_scratch);
        return false;
    }
    /* After a load or a free, a shader at the same address may be another
       one: nothing bound counts any more. */
    uint32_t redo = rs->prog.ready_gen != g_prog_gen ? (1u << DkStage_MaxGraphics) - 1u : 0;
    uint32_t raw = 0;
    for (uint32_t st = 0; st < DkStage_MaxGraphics; st++) {
        const NvnShader *s = sh[st];
        redo |= (uint32_t)(s != rs->prog.shader[st]) << st;
        rs->prog.shader[st] = sh[st];
        for (uint32_t k = 0; s && k < s->nsbuf; k++) {
            const uint32_t slot = s->sbuf[k].slot;
            raw |= (uint32_t)(slot >= O2N_PACK_SBUF_POOLS && slot <= O2N_PACK_SBUF_RAW2) << st;
        }
    }
    if (redo) {
        rs->prog.dirty |= (uint8_t)redo;
        rs->dirty |= NVN_DIRTY_GFX;
    }
    rs->prog.raw = (uint8_t)raw;
    rs->prog.key_vs = sh[DkStage_Vertex]->key;
    rs->prog.key_ps = sh[DkStage_Fragment] ? sh[DkStage_Fragment]->key : 0;
    rs->prog.ready_gen = g_prog_gen;
    rs->prog.ready = 1;
    return true;
}

/* Every program is loaded and its shaders are known. For each draw, so
   nothing is looked up again before a program changes. */
static inline bool draw_programs(NvnQueueHost *q)
{
    NvnReplayState *const rs = &q->rs;
    const bool known = rs->prog.ready && rs->prog.ready_gen == g_prog_gen;
    if (!known && !programs_ready(q)) {
        return false;
    }
    if (rs->prog.check_gs) {
        NvnShader *const gs = rs->prog.shader[DkStage_Geometry];
        rs->prog.check_gs = 0;
        if (gs && gs->gs_pt && !gs->gs_short) {
            gs_short_check(rs, gs);
        }
    }
    return true;
}

/* gpu_skip has this draw's shader in its list. */
static SELDOM bool draw_listed(const NvnReplayState *rs)
{
    if (!skip_leaves_out(rs)) {
        return false;
    }
    if (g_skip_draws_left_out++ == 0) {
        O2N_INFO("NVN: gpu_skip: here the first draw goes missing, for a shader in the list");
    }
    return true;
}

/* Makes q ready for a draw: programs, bindings, counters. False: the draw is
   left out. */
static bool draw_ready(NvnQueueHost *q)
{
    NvnReplayState *const rs = &q->rs;
    g_skip_last = false;
    if (!draw_programs(q)) {
        q->skipped_draws++;
        return false;
    }
    if (g_bisect_phase && bisect_leaves_out(rs)) {
        g_bisect_left_out++;
        return false;
    }
    if (!rs->vtx.ok && g_vtx_logged < 8) {
        vtx_check(q);
    }
    if (g_skip_n && draw_listed(rs)) {
        g_skip_last = true;
        return false;
    }
    if (rs->dirty & NVN_DIRTY_GFX) {
        flush_bindings(q, false);
    }
    if (rs->sbuf_missing & NVN_DIRTY_GFX) {
        sbuf_skip(q, "draw");
        return false;
    }
    compute_order(q); /* first: what it finds out is about the work before */
    q->draws++;
    fp_draw(q);
    mk_mark(q, false);
    return true;
}

/* NVN stage bits as DkStageFlag bits. */
static uint32_t nvn_stage_mask_to_dk(uint32_t m)
{
    uint32_t dk = 0;
    for (m &= (1u << NVN_STAGES) - 1u; m; m &= m - 1) {
        dk |= 1u << k_dk_stage[__builtin_ctz(m)];
    }
    return dk;
}

/* The stages of the mask (deko3d's) run program slot prog from now on. The
   compute stage is a bind point of its own: a bind changes it, the graphics
   stages, or both. */
static void stages_point(NvnReplayState *rs, uint32_t stages, uint32_t prog)
{
    if (stages & DkStageFlag_Compute) {
        rs->prog.compute = prog;
        rs->dirty |= NVN_DIRTY_COMPUTE;
    }
    const uint32_t gfx = stages & DkStageFlag_GraphicsMask;
    if (!gfx) {
        return;
    }
    for (uint32_t st = 0; st < DkStage_MaxGraphics; st++) {
        if (gfx >> st & 1) {
            rs->prog.gfx[st] = prog;
            rs->prog.over[st] = 0;
        }
    }
    rs->prog.dirty |= (uint8_t)gfx;
    rs->dirty |= NVN_DIRTY_GFX;
    rs->prog.ready = 0;
    rs->prog.check_gs = 1;
}

static void bind_program(NvnQueueHost *q, const RecProgram *r)
{
    NvnReplayState *const rs = &q->rs;
    const uint32_t asked = nvn_stage_mask_to_dk(r->stages);
    stages_point(rs, asked, r->prog);
    NvnProgHost *const p = nvn_prog_host(r->prog);
    if (!p || !prog_load(p)) {
        return;
    }
    const DkShader *gfx[NVN_STAGES], *compute = NULL;
    uint32_t ngfx = 0, left_out = 0;
    for (uint32_t i = 0; i < p->n; i++) {
        const NvnShader *const s = p->sh[i];
        const uint32_t stage = s->dk_stage;
        if (!(asked >> stage & 1)) {
            continue;
        }
        const bool graphics = stage < DkStage_MaxGraphics;
        if (s->scratch > q->scratch) {
            /* Not on this queue. A compute shader goes to the big-scratch
               queue at each dispatch; draws are left out (prog.over). */
            left_out |= 1u << stage;
            if (graphics) {
                rs->prog.over[stage] = 1;
            }
        } else if (graphics) {
            gfx[ngfx++] = &s->shader;
        } else {
            compute = &s->shader;
        }
    }
    /* Two calls: given a mask with the compute bit, deko3d binds one compute
       shader and ignores the rest, and a game may bind graphics programs
       with all bits (0xff). And none for the graphics stages when the
       program has only a compute shader: deko3d would switch them off, which
       the game did not ask for. */
    const uint32_t mask = asked & ~left_out & DkStageFlag_GraphicsMask;
    if (mask && (ngfx || !compute)) {
        dkCmdBufBindShaders(q->cb, mask, gfx, ngfx);
    }
    if (compute) {
        dkCmdBufBindShaders(q->cb, DkStageFlag_Compute, &compute, 1);
    }
}

/* gpu_barrier_l2 (o2n/config.h): the mode, and whether it is on just now
   (fp_window_log switches it in mode alternate). */
static bool g_barrier_l2;
static uint32_t g_barrier_l2_mode;

void o2n_nvn_set_barrier_l2(uint32_t mode)
{
    g_barrier_l2 = mode != O2N_BARRIER_L2_OFF;
    g_barrier_l2_mode = mode;
}

/* The deko3d barrier for the four order bits of a game barrier: the
   strongest one asked for. */
#define BARRIER_WAIT(b)                                                                            \
    ((b) & NVN_BARRIER_ORDER_INDIRECT_DATA     ? DkBarrier_Full                                    \
     : (b) & NVN_BARRIER_ORDER_PRIMITIVES      ? DkBarrier_Primitives                              \
     : (b) & NVN_BARRIER_ORDER_FRAGMENTS       ? DkBarrier_Fragments                               \
     : (b) & NVN_BARRIER_ORDER_FRAGMENTS_TILED ? DkBarrier_Tiles                                   \
                                               : DkBarrier_None)
#define BARRIER_WAIT4(b)                                                                           \
    BARRIER_WAIT(b), BARRIER_WAIT((b) + 1), BARRIER_WAIT((b) + 2), BARRIER_WAIT((b) + 3)
static const uint8_t k_barrier_wait[16] = {BARRIER_WAIT4(0), BARRIER_WAIT4(4), BARRIER_WAIT4(8),
                                           BARRIER_WAIT4(12)};
_Static_assert((NVN_BARRIER_ORDER_PRIMITIVES | NVN_BARRIER_ORDER_FRAGMENTS |
                NVN_BARRIER_ORDER_FRAGMENTS_TILED | NVN_BARRIER_ORDER_INDIRECT_DATA) == 15u,
               "barrier order bits");
_Static_assert(NVN_BARRIER_INVALIDATE_TEXTURE == DkInvalidateFlags_Image << 4 &&
                   NVN_BARRIER_INVALIDATE_SHADER == DkInvalidateFlags_Shader << 4 &&
                   NVN_BARRIER_INVALIDATE_TEXTURE_DESCRIPTOR == DkInvalidateFlags_Descriptors << 4 &&
                   NVN_BARRIER_INVALIDATE_ZCULL == DkInvalidateFlags_Zcull << 4,
               "barrier cache bits");

/* The caches a game barrier invalidates, as deko3d's bits. */
static uint32_t barrier_caches(uint32_t bits)
{
    /* The four single caches are the same bits in deko3d, 4 further down. */
    const uint32_t shaded = DkInvalidateFlags_Image | DkInvalidateFlags_Shader;
    const uint32_t others = DkInvalidateFlags_Descriptors | DkInvalidateFlags_Zcull;
    const uint32_t asked = bits >> 4 & (shaded | others);
    const bool l2 =
        (bits & NVN_BARRIER_INVALIDATE_L2_CACHE) || (g_barrier_l2 && (asked & shaded));
    return l2 ? asked | DkInvalidateFlags_L2Cache : asked;
}

/* A barrier of the game's, with the meaning the Switch 1 driver gives it:
   invalidating the texture or shader cache touches that cache only, and the
   L2 is flushed and invalidated just for the bit that says so (0x100). With
   gpu_barrier_l2 the other two flush the L2 as well. What the CPU writes and
   reads does not depend on it: every submit ends in a queue flush, where
   deko3d invalidates the L2, and syncs are signalled with a cache flush. */
static void barrier(NvnQueueHost *q, uint32_t bits)
{
    const uint32_t for_compute = NVN_BARRIER_ORDER_PRIMITIVES | NVN_BARRIER_ORDER_INDIRECT_DATA;
    const uint32_t for_draws = for_compute | NVN_BARRIER_ORDER_FRAGMENTS;
    if ((bits & NVN_BARRIER_INVALIDATE_TEXTURE) && (bits & for_draws)) {
        /* The targets drawn so far can be read: no gpu_target_barrier. */
        q->rs.rt.written = 0;
    }
    if (q->compute.open) {
        /* Compute work before it: waited for here, or it stays open. */
        const bool waited = bits & for_compute;
        q->compute.bits |= waited ? 0 : bits;
        q->compute.open = !waited;
        g_co_waited += waited;
    }
    DkBarrier wait = (DkBarrier)k_barrier_wait[bits & 15u];
    uint32_t caches = barrier_caches(bits);
    const uint32_t l2 = DkInvalidateFlags_L2Cache;
    if ((caches & l2) && (g_l2_wait & 1)) {
        /* gpu_l2_wait: the L2 flush on its own, behind a SetReference. */
        dkCmdBufBarrier(q->cb, wait, caches & ~l2);
        wait = DkBarrier_Full;
        caches = l2;
    }
    dkCmdBufBarrier(q->cb, wait, caches);
}

/* --- texture copies ------------------------------------------------------------ */

static uint32_t copy_flags(uint32_t f)
{
    return (f & NVN_COPY_LINEAR_FILTER ? DkBlitFlag_FilterLinear : 0u) |
           (f & NVN_COPY_MIRROR_X ? DkBlitFlag_FlipX : 0u) |
           (f & NVN_COPY_MIRROR_Y ? DkBlitFlag_FlipY : 0u) |
           (f & NVN_COPY_MIRROR_Z ? DkBlitFlag_FlipZ : 0u);
}

static DkImageRect rect(const NvnCopyRegion *r)
{
    return (DkImageRect){
        .x = (uint32_t)r->x,
        .y = (uint32_t)r->y,
        .z = (uint32_t)r->z,
        .width = (uint32_t)r->width,
        .height = (uint32_t)r->height,
        .depth = (uint32_t)r->depth,
    };
}

/* The NVN format one side of a copy is taken as, 0 for no texture. */
static uint32_t copy_format(const RecTarget *t)
{
    if (t->view.set & NVN_VIEW_FORMAT) {
        return t->view.format;
    }
    const NvnTexHost *h = nvn_tex_host(t->tex);
    return h ? h->format : 0;
}

/* The block size that format has: what a copy region counts in. */
static void copy_block(const RecTarget *t, uint32_t *bw, uint32_t *bh)
{
    o2n_nvn_block_size(copy_format(t), bw, bh);
}

/* Do blocks of two NVN formats have the same size in texels? */
static bool same_blocks(uint32_t a, uint32_t b)
{
    uint32_t aw, ah, bw, bh;
    o2n_nvn_block_size(a, &aw, &ah);
    o2n_nvn_block_size(b, &bw, &bh);
    return aw == bw && ah == bh;
}

/* The size in texels of one side of a copy, at its level. 0 x 0 if not
   known: no texture, or taken as a format with other blocks, so that the
   region counts something else. */
static Size2 copy_extent(const RecTarget *t)
{
    const NvnView *const v = &t->view;
    const NvnTexHost *const x = nvn_tex_host(t->tex);
    if (!x || ((v->set & NVN_VIEW_FORMAT) && !same_blocks(v->format, x->format))) {
        return (Size2){0, 0};
    }
    /* The game counts levels from its first; the image starts at level cut. */
    const uint32_t asked = (v->set & NVN_VIEW_LEVELS) ? v->base_level : 0;
    const uint32_t level = asked > x->cut ? asked - x->cut : 0;
    return (Size2){level_side(x->width, level), level_side(x->height, level)};
}

/* How much of len texels from at on lies inside a side of size texels (0:
   not known, all of it). */
static inline uint32_t copy_inside(uint32_t at, uint32_t len, uint32_t size)
{
    if (!size || at + len <= size) {
        return len;
    }
    return at < size ? size - at : 0;
}

/* Cuts an unscaled copy to what both textures have. A size patch
   (scene_size) can shrink a texture but not the region the game copies, and
   the copy engine would write past the end. False: nothing left to copy.
   Scaled ones go as they are: the 2D engine clips to its surfaces. */
static bool copy_fit(const RecTarget *s, DkImageRect *sr, const RecTarget *d, DkImageRect *dr)
{
    const Size2 want = {sr->width, sr->height};
    if (dr->width != want.w || dr->height != want.h) {
        return true;
    }
    const Size2 from = copy_extent(s), to = copy_extent(d);
    const Size2 fits = {copy_inside(dr->x, copy_inside(sr->x, want.w, from.w), to.w),
                        copy_inside(dr->y, copy_inside(sr->y, want.h, from.h), to.h)};
    static uint32_t told;
    if ((fits.w != want.w || fits.h != want.h) && told++ < 4) {
        O2N_INFO("NVN: only %ux%u of a texture copy of %ux%u are inside both textures (%ux%u -> "
                 "%ux%u): the rest is left out",
                 fits.w, fits.h, want.w, want.h, from.w, from.h, to.w, to.h);
    }
    sr->width = dr->width = fits.w;
    sr->height = dr->height = fits.h;
    return fits.w && fits.h;
}

/* Whether the 2D engine can work in an NVN format: deko3d gives no 2D usage
   to block-compressed and RGB32 images (nvn.c o2n_nvn_layout). */
static bool format_2d_ok(uint32_t format)
{
    const O2nNvnFormat *f = o2n_nvn_format(format);
    if (!f || !f->image) {
        return false;
    }
    uint32_t bw, bh;
    o2n_nvn_block_size(format, &bw, &bh);
    const bool rgb32 = f->image >= DkImageFormat_RGB32_Float && f->image <= DkImageFormat_RGB32_Sint;
    return bw * bh <= 1 && !rgb32;
}

/* Whether it can take one side of a copy: the texture as it was made, and as
   what the copy takes it for. Not a texel buffer. (A 3D texture has no 2D
   usage either; its slices pass through 2D images: blit_image.) */
static bool copy_2d_ok(const RecTarget *t)
{
    const NvnTexHost *h = nvn_tex_host(t->tex);
    return h && !h->buffer && format_2d_ok(h->format) && format_2d_ok(copy_format(t));
}

/* Whether a texture to texture copy must convert. NVN converts between
   formats: the Switch 1 driver sends all such copies through the 2D engine,
   each side in its own format (with the codes of deko3d's engine2dFmt:
   integer and depth formats as others of the same size). Copies within one
   format, unscaled or not filtered, keep their bytes, and use the copy
   engine here. So does a pair the 2D engine cannot do, wrongly; each pair
   is logged once. */
static bool copy_converts(const RecCopyT2T *r)
{
    const uint32_t from = copy_format(&r->src), to = copy_format(&r->dst);
    if (from == to) {
        return false;
    }
    const bool ok = copy_2d_ok(&r->src) && copy_2d_ok(&r->dst);
    static uint64_t pairs[16];
    static uint32_t npairs;
    if (!key_note(pairs, &npairs, 16, from << 16 | to)) {
        return ok;
    }
    if (!ok) {
        O2N_ERR("NVN: the 2D engine cannot convert a texture copy from NVN format 0x%x to 0x%x "
                "(textures %u to %u; one is block-compressed, RGB32 or a texel buffer): the raw "
                "bytes are copied as they are",
                from, to, r->src.tex, r->dst.tex);
        return false;
    }
    O2N_INFO("NVN: a texture copy that also converts, by the 2D engine: format 0x%x to 0x%x, "
             "texture %u to %u (told once)",
             from, to, r->src.tex, r->dst.tex);
    return true;
}

/* A rectangle of texels in blocks of bw x bh, those cut through included. */
static DkImageRect block_rect(DkImageRect r, uint32_t bw, uint32_t bh)
{
    r.width = (r.width + (bw - 1)) / bw;
    r.height = (r.height + (bh - 1)) / bh;
    r.x /= bw;
    r.y /= bh;
    return r;
}

static bool g_copy_blocks_seen; /* a block-compressed copy was logged */

/* What an OP_UNSUPPORTED record stands for (U_*). */
static const char *const k_unsupported[U_COUNT] = {
    [0] = "?",
    [U_XFB_BEGIN] = "transform feedback begin",
    [U_XFB_END] = "transform feedback end",
    [U_XFB_BIND] = "transform feedback buffer",
    [U_XFB_DRAW] = "transform feedback draw",
    [U_XFB_PAUSE] = "transform feedback pause",
    [U_XFB_RESUME] = "transform feedback resume",
    [U_DRAW_TEXTURE] = "draw texture",
    [U_SUBROUTINES] = "shader subroutines",
    [U_CONDITIONAL] = "conditional rendering",
};

/* --- frame capture (diagnostic) ------------------------------------------------------
 *
 * Logs the records replayed between two game presents, a line or more each:
 * what the game draws in a frame. Service thread, as replay and present are.
 * The kinds of capture, and when they start: */
static const uint64_t k_cap_at[] = {60, 1800}; /* all records after these presents, */
#define CAP_MAX_LINES 600u                     /* up to this many lines */
/* The compute work (cap_compute_op) of CAP_IMAGE_FRAMES frames once the game
   has registered its first image. */
#define CAP_IMAGE_FRAMES 3u
#define CAP_IMAGE_LINES 1500u
/* The periodic diagnostic frames (diag_index), without the passes that have
   no colour target or 4 and more: shadow maps, depth prepass and G-buffer
   are thousands of draws, lighting and post-processing are the rest. */
#define CAP_3D_LINES 4000u /* the log ring has 8192 lines */
/* The destination-alpha capture. Menus are often drawn with masks in the
   target's alpha: first a quad sets it to zero, then a shape fills it in, and
   the colour that follows is blended by it. With the diagnostics setting on,
   the first blend state that uses such a factor is logged, once a run, along
   with the HL_BEFORE records that led to it (the flight recorder has them)
   and everything else the frame does to that target; draws that are small
   come with samplers and vertices. It has to be this frame, because a menu
   may only be redrawn when something in it changes. The snapshots that go
   with it make the game stand still for seconds. */
#define CAP_HL_LINES 900u
#define HL_BEFORE 96u

static bool g_cap_on;
/* What it logs: all records, compute work, the periodic frames' passes, or
   what is drawn into the destination-alpha capture's target. */
enum { CAP_ALL, CAP_COMPUTE, CAP_SCENE, CAP_ALPHA };
static uint32_t g_cap_kind;
static bool g_cap_skip; /* this pass is left out */
static uint32_t g_cap_lines, g_cap_records, g_cap_max = CAP_MAX_LINES;
static uint64_t g_cap_frame;
static bool g_cap_image_done;
static uint32_t g_cap_image_left;

/* The destination-alpha capture: 0 waits for its blend state, 2 runs until
   the next present, 3 done; its target. While it is not done, the target
   each queue has bound and the last vertex buffer 0. */
static uint32_t g_hl;
static RecTarget g_hl_cur_target[NVN_MAX_QUEUES];
static uint32_t g_hl_cur_rt[NVN_MAX_QUEUES], g_hl_rt; /* texture slots */
static uint64_t g_cap_vb, g_cap_vb_size;
static uint32_t g_cap_vb_stride;

/* From the flight recorder, further down. */
static void fr_dump_writes(uint32_t qi, uint64_t hi, const char *why);
static void fr_dump(uint32_t qi, uint64_t lo, uint64_t hi, const char *why);

/* What the captures and reports call an op. */
static const char *const k_op_name[OP_COUNT] = {
    /* targets and clears */
    [OP_RENDER_TARGETS] = "render targets",
    [OP_CLEAR_COLOR] = "clear colour",
    [OP_CLEAR_DS] = "clear depth/stencil",
    [OP_CLEAR_TEX] = "clear texture",
    [OP_CLEAR_BUF] = "clear buffer",
    [OP_RESOLVE] = "multisample resolve",
    /* bindings */
    [OP_PROGRAM] = "program",
    [OP_UBO] = "uniform buffer",
    [OP_UPDATE_UBO] = "uniform buffer update",
    [OP_PUSH_CONST] = "push constants",
    [OP_SSBO] = "storage buffer",
    [OP_TEXTURE] = "texture",
    [OP_IMAGE] = "image",
    [OP_SEP_TEXTURE] = "separate texture",
    [OP_SEP_SAMPLER] = "separate sampler",
    [OP_TEX_POOL] = "texture pool",
    [OP_SAMP_POOL] = "sampler pool",
    [OP_VBUF] = "vertex buffer",
    [OP_DEFER] = "deferred bind",
    /* state */
    [OP_VATTRIB] = "vertex attributes",
    [OP_VSTREAM] = "vertex streams",
    [OP_VIEWPORTS] = "viewports",
    [OP_DEPTH_RANGES] = "depth ranges",
    [OP_SCISSORS] = "scissors",
    [OP_BLEND] = "blend",
    [OP_COLOR] = "colour state",
    [OP_CHMASK] = "channel mask",
    [OP_DEPTH_STENCIL] = "depth/stencil state",
    [OP_DEPTH_BOUNDS] = "depth bounds",
    [OP_STENCIL] = "stencil",
    [OP_POLYGON] = "polygon state",
    [OP_POLY_OFFSET] = "polygon offset",
    [OP_RAST_DISCARD] = "rasterizer discard",
    [OP_MULTISAMPLE] = "multisample",
    [OP_PRIM_RESTART] = "primitive restart",
    [OP_PATCH_SIZE] = "patch size",
    [OP_STATE] = "state",
    /* work */
    [OP_DRAW] = "DRAW",
    [OP_DRAW_IDX] = "DRAW indexed",
    [OP_DRAW_INDIRECT] = "DRAW indirect",
    [OP_DRAW_IDX_INDIRECT] = "DRAW indexed indirect",
    [OP_MULTI_DRAW_COUNT] = "DRAW indirect count",
    [OP_DISPATCH] = "DISPATCH",
    [OP_DISPATCH_INDIRECT] = "DISPATCH indirect",
    [OP_COPY_BUF] = "copy buffer",
    [OP_COPY_B2T] = "copy buffer to texture",
    [OP_COPY_T2T] = "copy texture",
    [OP_COPY_T2B] = "copy texture to buffer",
    /* order and reports */
    [OP_BARRIER] = "barrier",
    [OP_FENCE] = "fence",
    [OP_WAIT] = "wait",
    [OP_EVENT] = "event",
    [OP_COUNTER] = "counter",
    [OP_REPORT_VALUE] = "report value",
    [OP_UNSUPPORTED] = "unsupported",
};

static const char *op_name(uint32_t op)
{
    return op < OP_COUNT && k_op_name[op] ? k_op_name[op] : "?";
}

/* Where the CPU reads the size bytes at a GPU address; NULL if they are in no
   pool's block. Service thread (gpu_cpu_span). */
static const uint8_t *cap_cpu(uint64_t gpu, uint64_t size)
{
    GpuCpuSpan s;
    if (!gpu_cpu_span(gpu, size, &s)) {
        return NULL;
    }
    return s.cpu + (gpu - s.lo);
}

/* The GPU address of a texture's image, 0 if it has none. Not t->gpu, the
   address of its storage: most block-linear textures are in image mappings
   of the runtime's own. */
static uint64_t tex_img_gpu(const NvnTexHost *t)
{
    if (!t || t->buffer || !t->bytes || (t->used && !t->ok)) {
        return 0; /* neither used nor ok: finalized, and the image is still there */
    }
    const DkGpuAddr gpu = dkImageGetGpuAddr(&t->img);
    return gpu != DK_GPU_ADDR_INVALID ? gpu : 0;
}

/* The texture a handle's id was last registered with, NULL if none. */
static const NvnRegEntry *handle_reg(uint32_t op, uint64_t handle)
{
    const uint32_t id = (uint32_t)handle & 0xFFFFFu;
    return op == OP_IMAGE ? nvn_reg_find_image(id) : nvn_reg_find(false, id);
}

/* Text put together from pieces; what does not fit is cut off. */
typedef struct {
    char *s;
    size_t size, len;
} CapText;

static void cap_text_add(CapText *t, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void cap_text_add(CapText *t, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    const int n = o2n_vsnprintf(t->s + t->len, t->size - t->len, fmt, ap);
    va_end(ap);
    t->len += n > 0 ? (size_t)n : 0;
    t->len = t->len < t->size ? t->len : t->size - 1;
}

/* n words in hex, as many as fit whole. */
static void cap_text_words(CapText *t, const uint32_t *w, uint32_t n)
{
    for (uint32_t i = 0; i < n && t->len + 10 < t->size; i++) {
        cap_text_add(t, "%s%x", i ? " " : "", w[i]);
    }
}

static uint32_t view_layer(const NvnView *v)
{
    return (v->set & NVN_VIEW_LAYERS) ? v->min_layer : 0;
}

/* One end of a copy, or a clear: slot, size, format (and the view's), image
   address and size, level and layer, region. */
static void text_side(CapText *t, const RecTarget *side, const NvnCopyRegion *r)
{
    static const NvnTexHost none;
    const NvnTexHost *h = nvn_tex_host(side->tex);
    h = h ? h : &none;
    cap_text_add(t, "%u %ux%u f%x", side->tex, h->width, h->height, h->format);
    if (side->view.set & NVN_VIEW_FORMAT) {
        cap_text_add(t, " as %x", side->view.format);
    }
    cap_text_add(t, " @0x%lx+%lx L%u/%u [%d,%d,%d %dx%dx%d]", LU(tex_img_gpu(h)), LU(h->ibytes),
             view_level(&side->view), view_layer(&side->view), r->x, r->y, r->z, r->width,
             r->height, r->depth);
}

/* A record to tell about: its op, and the size bytes at pl that there are of
   its payload. */
typedef struct {
    const void *pl;
    uint32_t op, size;
} CapRec;

/* The bound targets, with where their images are: a GPU fault names an
   address. */
static void text_targets(CapText *t, const CapRec *rec)
{
    static const NvnTexHost none;
    const RecRenderTargets *r = rec->pl;
    cap_text_add(t, "%u colour:", r->ncolor);
    for (uint32_t i = 0; i < r->ncolor && i < 8 && t->len + 72 < t->size; i++) {
        const RecTarget *c = &r->color[i];
        if (!c->tex) {
            cap_text_add(t, " -");
            continue;
        }
        const NvnTexHost *h = nvn_tex_host(c->tex);
        h = h ? h : &none;
        cap_text_add(t, " tex %u (%ux%u fmt 0x%x", c->tex, h->width, h->height, h->format);
        if (c->view.set & NVN_VIEW_FORMAT) {
            cap_text_add(t, " as 0x%x", c->view.format);
        }
        cap_text_add(t, " at 0x%lx+0x%lx L%u/%u)", LU(tex_img_gpu(h)), LU(h->ibytes),
                 view_level(&c->view), view_layer(&c->view));
    }
    const NvnTexHost *d = nvn_tex_host(r->depth.tex);
    d = d ? d : &none;
    cap_text_add(t, "; depth tex %u (fmt 0x%x at 0x%lx+0x%lx L%u/%u)", r->depth.tex, d->format,
             LU(tex_img_gpu(d)), LU(d->ibytes), view_level(&r->depth.view),
             view_layer(&r->depth.view));
}

static void text_program(CapText *t, const CapRec *rec)
{
    const RecProgram *r = rec->pl;
    const NvnProgHost *p = nvn_prog_host(r->prog);
    cap_text_add(t, "slot %u stages 0x%x state %u:", r->prog, r->stages, p ? p->state : 0);
    for (uint32_t s = 0; p && s < NVN_STAGES && t->len + 24 < t->size; s++) {
        if (p->keyed[s]) {
            cap_text_add(t, " s%u %016lx%s", s, LU(p->key[s]), p->sh[s] ? "" : " (none)");
        }
    }
}

static void text_buffer(CapText *t, const CapRec *rec)
{
    const RecBuffer *r = rec->pl;
    cap_text_add(t, "stage %u slot %u addr 0x%lx size 0x%lx", r->stage, r->slot, LU(r->addr),
             LU(r->size));
    if (rec->op != OP_UBO || r->size < 32) {
        return;
    }
    const uint32_t *w = (const uint32_t *)cap_cpu(r->addr, 32);
    if (w) {
        cap_text_add(t, "; words ");
        cap_text_words(t, w, 8);
    } else {
        cap_text_add(t, "; not in any pool block");
    }
}

static void text_handle(CapText *t, const CapRec *rec)
{
    const RecHandle *r = rec->pl;
    cap_text_add(t, "stage %u slot %u handle 0x%lx", r->stage, r->slot, LU(r->handle));
    if (rec->op == OP_SEP_SAMPLER) {
        cap_text_add(t, " (sampler %u)", (uint32_t)(r->handle >> 20) & 0xFFFu);
        return;
    }
    const NvnRegEntry *e = handle_reg(rec->op, r->handle);
    const NvnTexHost *h = e ? nvn_tex_host(e->slot) : NULL;
    if (h && t->len + 90 < t->size) {
        cap_text_add(t,
                 " -> tex %u (%ux%u fmt 0x%x at 0x%lx, view set 0x%x fmt 0x%x level %u "
                 "layer %u)",
                 e->slot, h->width, h->height, h->format, LU(h->gpu), e->view.set, e->view.format,
                 e->view.base_level, e->view.min_layer);
    }
}

static void text_clear(CapText *t, const CapRec *rec)
{
    if (rec->op == OP_CLEAR_TEX) {
        const RecClearTex *c = rec->pl;
        text_side(t, &c->dst, &c->r);
        cap_text_add(t, " mask 0x%x", c->mask);
    } else if (rec->op == OP_CLEAR_DS) {
        const RecClearDs *c = rec->pl;
        cap_text_add(t, "depth %d/1000 mask %u, stencil %u mask 0x%x", (int)(c->depth * 1000.0f),
                     c->depth_mask, c->stencil, c->stencil_mask);
    } else {
        const RecClearColor *c = rec->pl;
        cap_text_add(t, "target %u mask 0x%x rgba bits ", c->index, c->mask);
        cap_text_add(t, "%08x %08x %08x %08x", c->rgba[0], c->rgba[1], c->rgba[2], c->rgba[3]);
    }
}

/* A copy or a resolve, "from -> to". A buffer has only its address. */
static void text_copy(CapText *t, const CapRec *rec)
{
    static const NvnCopyRegion whole;
    static const char to[] = " -> ";
    if (rec->op == OP_COPY_B2T) {
        const RecCopyB2T *c = rec->pl;
        cap_text_add(t, "0x%lx%s", LU(c->src), to);
        text_side(t, &c->dst, &c->r);
    } else if (rec->op == OP_COPY_T2B) {
        const RecCopyT2B *c = rec->pl;
        text_side(t, &c->src, &c->r);
        cap_text_add(t, "%s0x%lx", to, LU(c->dst));
    } else if (rec->op == OP_RESOLVE) {
        const RecResolve *c = rec->pl;
        text_side(t, &c->src, &whole);
        cap_text_add(t, "%s", to);
        text_side(t, &c->dst, &whole);
    } else {
        const RecCopyT2T *c = rec->pl;
        text_side(t, &c->src, &c->sr);
        cap_text_add(t, "%s", to);
        text_side(t, &c->dst, &c->dr);
        cap_text_add(t, " fl %x m%u", c->flags, c->mark);
    }
}

/* Viewports (4 floats each), depth ranges (2) and scissors (4 integers): the
   first of them, in whole numbers. */
static void text_rects(CapText *t, const CapRec *rec)
{
    int v[4] = {0};
    const RecFloats *f = rec->pl;
    const RecInts *n = rec->pl;
    _Static_assert(offsetof(RecFloats, v) == offsetof(RecInts, v) &&
                       offsetof(RecFloats, n) == offsetof(RecInts, n) &&
                       offsetof(RecFloats, first) == offsetof(RecInts, first),
                   "the same head");
    if (!f->n) {
        return;
    }
    for (uint32_t i = 0; i < (rec->op == OP_DEPTH_RANGES ? 2u : 4u); i++) {
        v[i] = rec->op == OP_SCISSORS ? (int)n->v[i] : (int)f->v[i];
    }
    cap_text_add(t, "first %u, %u; [0] %d %d %d %d", f->first, f->n, v[0], v[1], v[2], v[3]);
}

static void text_pool(CapText *t, const CapRec *rec)
{
    const RecPool *pool = rec->pl;
    cap_text_add(t, "addr 0x%lx, %u entries", LU(pool->addr), pool->n);
}

static void text_draw(CapText *t, const CapRec *rec)
{
    if (rec->op == OP_DRAW) {
        const RecDraw *d = rec->pl;
        cap_text_add(t, "prim %u first %u count %u", d->prim, d->first, d->count);
        cap_text_add(t, " instances %u", d->instances);
    } else {
        const RecDrawIdx *d = rec->pl;
        cap_text_add(t, "prim %u type %u count %u", d->prim, d->type, d->count);
        cap_text_add(t, " instances %u base vertex %d ib 0x%lx", d->instances, d->base_vertex,
                     LU(d->ib));
    }
}

/* Who tells about which record, and for those with much payload how much of
   it that takes: the flight recorder may have less. All others, and those cut
   short, are told as words. */
static const struct {
    void (*say)(CapText *t, const CapRec *rec);
    uint32_t whole;
} k_record_text[OP_COUNT] = {
    [OP_RENDER_TARGETS] = {text_targets, 0},
    [OP_CLEAR_COLOR] = {text_clear, 0},
    [OP_CLEAR_DS] = {text_clear, 0},
    [OP_CLEAR_TEX] = {text_clear, sizeof(RecClearTex)},
    [OP_COPY_T2T] = {text_copy, sizeof(RecCopyT2T)},
    [OP_COPY_B2T] = {text_copy, sizeof(RecCopyB2T)},
    [OP_COPY_T2B] = {text_copy, sizeof(RecCopyT2B)},
    [OP_RESOLVE] = {text_copy, sizeof(RecResolve)},
    [OP_VIEWPORTS] = {text_rects, 0},
    [OP_DEPTH_RANGES] = {text_rects, 0},
    [OP_SCISSORS] = {text_rects, 0},
    [OP_PROGRAM] = {text_program, 0},
    [OP_UBO] = {text_buffer, 0},
    [OP_SSBO] = {text_buffer, 0},
    [OP_VBUF] = {text_buffer, 0},
    [OP_TEXTURE] = {text_handle, 0},
    [OP_IMAGE] = {text_handle, 0},
    [OP_SEP_TEXTURE] = {text_handle, 0},
    [OP_SEP_SAMPLER] = {text_handle, 0},
    [OP_TEX_POOL] = {text_pool, 0},
    [OP_SAMP_POOL] = {text_pool, 0},
    [OP_DRAW] = {text_draw, 0},
    [OP_DRAW_IDX] = {text_draw, 0},
};

/* The main values of a record, as text in the dsz bytes at d. */
static void cap_format(char *d, size_t dsz, uint32_t op, const void *pl, uint32_t size)
{
    CapText t = {d, dsz, 0};
    const CapRec rec = {pl, op, size};
    d[0] = 0;
    if (op < OP_COUNT && k_record_text[op].say && size >= k_record_text[op].whole) {
        k_record_text[op].say(&t, &rec);
    } else {
        cap_text_words(&t, pl, size / 4 < 8 ? size / 4 : 8);
    }
}

/* A record's bytes per index. */
static uint32_t index_size(uint32_t type)
{
    return type == 0 ? 1 : type == 1 ? 2 : 4;
}

static uint32_t index_at(const uint8_t *ib, uint32_t size, uint32_t i)
{
    switch (size) {
    case 1:
        return ib[i];
    case 2:
        return ((const uint16_t *)ib)[i];
    default:
        return ((const uint32_t *)ib)[i];
    }
}

/* Lines about record idx of q, all counted. */
typedef struct {
    uint32_t queue;
    uint64_t idx;
} CapAt;

static void cap_line(const CapAt *at, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void cap_line(const CapAt *at, const char *fmt, ...)
{
    char s[O2N_LOG_LINE_MAX];
    va_list ap;
    va_start(ap, fmt);
    o2n_vsnprintf(s, sizeof(s), fmt, ap);
    va_end(ap);
    g_cap_lines++;
    O2N_INFO("NVN cap q%u #%lu %s", at->queue, LU(at->idx), s);
}

static bool cap_room(void)
{
    return g_cap_lines < g_cap_max;
}

/* A line with n words from w. */
static void cap_words(const CapAt *at, const char *what, const uint32_t *w, uint32_t n)
{
    char s[200];
    CapText t = {s, sizeof(s), 0};
    s[0] = 0;
    cap_text_words(&t, w, n);
    cap_line(at, "%s: %s", what, s);
}

/* The bytes at w of a texture, a line for each 64 of them, counted in units
   of `unit` bytes. */
static void cap_rows(const CapAt *at, uint32_t slot, const char *name, uint32_t unit,
                     const uint32_t *w, uint32_t bytes)
{
    for (uint32_t off = 0, n; off < bytes && cap_room(); off += n) {
        n = bytes - off < 64 ? bytes - off : 64;
        char what[64];
        o2n_snprintf(what, sizeof(what), "texture %u %s %u..%u", slot, name, off / unit,
                     (off + n) / unit - 1);
        cap_words(at, what, w + off / 4, n / 4);
    }
}

/* The bytes of a small texture, often a fill or a mask, which decide what a
   draw with it does. Up to 256 bytes (a histogram, the exposure) all of it;
   up to 64x64 texels a few: +0, +16 and +64 are rows of a row-major layout
   and of a GOB. The destination-alpha capture gets 128 bytes: the first two
   rows of sectors of a GOB, which are all blocks of a small mask. */
static void cap_texture(const CapAt *at, uint32_t op, const RecHandle *r)
{
    const NvnRegEntry *reg = handle_reg(op, r->handle);
    const NvnTexHost *t = reg ? nvn_tex_host(reg->slot) : NULL;
    if (!t || !cap_room()) {
        return;
    }
    const uint32_t *w;
    if (t->bytes && t->bytes <= 256 && (w = (const uint32_t *)cap_cpu(t->gpu, t->bytes))) {
        cap_rows(at, reg->slot, "words", 4, w, (uint32_t)t->bytes & ~3u);
        return;
    }
    const bool alpha = g_cap_kind == CAP_ALPHA, small = t->width * t->height <= 64 * 64;
    w = small ? (const uint32_t *)cap_cpu(t->gpu, alpha ? 128 : 80) : NULL;
    if (w && alpha) {
        cap_rows(at, reg->slot, "bytes", 1, w, 128);
    } else if (w) {
        char row[3][40];
        static const uint8_t k_first[3] = {0, 4, 16}; /* their words */
        for (uint32_t i = 0; i < 3; i++) {
            const uint32_t *v = w + k_first[i];
            o2n_snprintf(row[i], sizeof(row[i]), "%08x %08x %08x %08x", v[0], v[1], v[2], v[3]);
        }
        cap_line(at, "texture %u: %s at +0, %s at +16, %s at +64", reg->slot, row[0], row[1],
                 row[2]);
    }
}

/* The descriptor of a texture handle's sampler. */
static void cap_sampler(const CapAt *at, const NvnReplayState *rs, const RecHandle *r)
{
    const uint32_t id = (uint32_t)(r->handle >> 20) & 0xFFFu;
    if (!rs->bound.samp_pool[0] || id >= rs->bound.samp_pool[1] || !cap_room()) {
        return;
    }
    const uint32_t *w = (const uint32_t *)cap_cpu(rs->bound.samp_pool[0] + id * 32u, 32);
    if (w) {
        char what[40];
        o2n_snprintf(what, sizeof(what), "sampler %u descriptor", id);
        cap_words(at, what, w, 8);
    }
}

/* The vertices of a small draw: the first 4 different ones, 16 words each at
   most, from vertex buffer 0. */
static void cap_vertices(const CapAt *at, const RecDrawIdx *r)
{
    const uint32_t size = index_size(r->type);
    const uint8_t *ib = r->count && r->count <= 12 ? cap_cpu(r->ib, r->count * size) : NULL;
    if (!ib || !g_cap_vb || !g_cap_vb_stride) {
        return;
    }
    const uint32_t bytes = g_cap_vb_stride < 64 ? g_cap_vb_stride : 64;
    uint32_t seen[4], nseen = 0;
    for (uint32_t i = 0; i < r->count && nseen < 4; i++) {
        const uint32_t ix = index_at(ib, size, i);
        uint32_t k = 0;
        while (k < nseen && seen[k] != ix) {
            k++;
        }
        if (k < nseen) {
            continue;
        }
        seen[nseen++] = ix;
        const int64_t v = (int64_t)ix + r->base_vertex;
        const uint64_t off = (uint64_t)v * g_cap_vb_stride;
        if (v < 0 || off + bytes > g_cap_vb_size || !cap_room()) {
            continue;
        }
        const uint32_t *w = (const uint32_t *)cap_cpu(g_cap_vb + off, bytes);
        if (w) {
            char what[64];
            o2n_snprintf(what, sizeof(what), "vertex %ld (stride %u)", (long)v, g_cap_vb_stride);
            cap_words(at, what, w, bytes / 4);
        }
    }
}

/* Words 8 to 31 of a uniform buffer: compute passes have bounds and scales
   in the first 8, materials an alpha test's threshold and the like behind
   those, fullscreen passes their depth in word 30. */
static void cap_uniforms(const CapAt *at, const RecBuffer *r)
{
    const uint32_t *w = r->size >= 128 && cap_room()
                            ? (const uint32_t *)cap_cpu(r->addr + 32, 96)
                            : NULL;
    if (w) { /* a line has O2N_LOG_LINE_MAX characters at most */
        cap_words(at, "uniform buffer words 8..15", w, 8);
        cap_words(at, "uniform buffer words 16..31", w + 8, 16);
    }
}

/* Logs record idx of queue q, and what it points to. */
static void cap_log(const NvnQueueHost *q, uint64_t idx, uint32_t op, const void *pl,
                    uint32_t size)
{
    const CapAt at = {queue_index(q) + 1, idx};
    const bool alpha = g_cap_kind == CAP_ALPHA;
    char d[200];
    cap_format(d, sizeof(d), op, pl, size);
    cap_line(&at, "%s: %s", op_name(op), d);
    if (op == OP_TEXTURE || op == OP_IMAGE) {
        cap_texture(&at, op, pl);
    }
    if (alpha && op == OP_TEXTURE) {
        cap_sampler(&at, &q->rs, pl);
    } else if (alpha && op == OP_DRAW_IDX) {
        cap_vertices(&at, pl);
    } else if (op == OP_UBO) {
        cap_uniforms(&at, pl);
    }
}

/* The records a capture of compute work logs. */
static bool cap_compute_op(uint32_t op)
{
    switch (op) {
    case OP_PROGRAM:
    case OP_TEX_POOL:
    case OP_IMAGE:
    case OP_SSBO:
    case OP_DISPATCH:
    case OP_DISPATCH_INDIRECT:
    case OP_BARRIER:
    case OP_COPY_BUF:
    case OP_COPY_B2T:
    case OP_COPY_T2T:
    case OP_COPY_T2B:
        return true;
    default:
        return false;
    }
}

/* Whether the capture's kind logs this record. For two kinds that is up to
   the targets bound last. */
static bool cap_wants(uint32_t op, const void *pl)
{
    const RecRenderTargets *const bind = op == OP_RENDER_TARGETS ? pl : NULL;
    switch (g_cap_kind) {
    case CAP_COMPUTE:
        return cap_compute_op(op);
    case CAP_SCENE:
        if (bind) {
            g_cap_skip = bind->ncolor - 1u >= 3u;
        }
        return bind || !g_cap_skip; /* a pass left out still shows its targets */
    case CAP_ALPHA:
        if (bind) {
            g_cap_skip = !bind->ncolor || bind->color[0].tex != g_hl_rt;
        }
        return !g_cap_skip;
    default:
        return true;
    }
}

/* For each record replayed during a capture. */
static void cap_record(const NvnQueueHost *q, uint32_t op, const void *pl, uint32_t size)
{
    g_cap_records++;
    if (cap_wants(op, pl) && cap_room()) {
        cap_log(q, q->records, op, pl, size);
    }
}

/* --- record extras -------------------------------------------------------------------
 *
 * What the replay of a record does besides its commands. The replay reads
 * one word for that, on a cache line that is written only when one of the
 * bits changes: the flags themselves are on lines that other threads write
 * all the time (the shader cache's lock, the image registrations), and to
 * read those and the draw dump's state for each record took a large part of
 * the graphics service thread's time. */
#define RX_DIAG 1u  /* diagnostics: the destination-alpha watch, captures, the pass summary */
#define RX_FIRST 2u /* the first image is registered, its capture is to start */
#define RX_DD 4u    /* the draw dump wants all records (dd_record, dd_gate), */
#define RX_DD_VB 8u /* or, armed, only the vertex buffer bindings */
#define RX_FR 16u   /* the flight recorder keeps records: the log takes info lines */
#define RX_SLOW (RX_DIAG | RX_FIRST | RX_DD) /* those done in rec_extras */
/* In a cache line of its own: the replay reads it for each record. */
static struct {
    _Alignas(64) uint32_t bits;
} g_rx;

/* From any thread. */
static void rx_set(uint32_t bit, bool on)
{
    const bool is = __atomic_load_n(&g_rx.bits, __ATOMIC_RELAXED) & bit;
    if (is == on) {
        return;
    }
    if (on) {
        __atomic_or_fetch(&g_rx.bits, bit, __ATOMIC_RELAXED);
    } else {
        __atomic_and_fetch(&g_rx.bits, ~bit, __ATOMIC_RELAXED);
    }
}

/* nvn.c: the game has just registered its first image. */
void o2n_nvn_rx_first_image(void)
{
    rx_set(RX_FIRST, true); /* rec_extras starts the capture */
}

/* --- draw dump (diagnostic) ---------------------------------------------------------
 *
 * Writes all that is replayed in N presents to logs/draw-dump.bin, whatever
 * the diagnostics setting is: each record as a line of text (cap_format),
 * and for each draw its indices, the vertices in its range from every vertex
 * buffer, and the buffers of its vertex and fragment stages; for each
 * texture bind the texture's and the sampler's descriptor. It is for a
 * glitch that is there for a frame or two in hundreds, where one needs the
 * numbers of that frame; the frame capture has a fixed frame and only the
 * first words of a buffer.
 *
 * A file starts it, O2N_DRAWDUMP_NAME in the game's folder or, as with
 * older titles, O2N_DRAWDUMP_FILE. It is deleted then, so that the next
 * start does not write over the dump. It says when:
 *   "after M frames N"       from present M on
 *   "on kept frames N"       at the first draw into a texture the game had
 *                            finalized (o2n/texkeep.h)
 *   "on shader K frames N"   at the first draw with the shader key K (16 hex
 *                            digits) in its vertex or fragment stage
 *   "on size WxH frames N"   at the first write into a texture of that size:
 *                            a pass, a clear, a copy or an image bind
 *   "on sticks frames N"     once both sticks of a controller are pressed in
 *                            (looked at in each present), for a player who
 *                            sees the picture
 * The last four may have " after M" at the end: not before present M. The
 * draw_dump_sticks setting is "on sticks" without a file.
 *
 * The file: "O2NDRAW1", then entries {u32 tag, u32 bytes behind these two, a
 * multiple of 4}:
 *   1 a record     {u32 queue, u32 op, u64 present, u64 record, text}
 *   2 memory       {u32 kind, u32 stage or slot, u64 GPU address, u32 bytes,
 *                  u32 stride, i32 first vertex, u32 queue, the bytes}
 *   3 a present    {u64 n}
 *   4 a texture    {u32 slot, width, rows here, height, NVN format, block
 *                  width, block height, bytes per block, first width, first
 *                  height (o2n_nvn_abi full_w: made smaller in place), flags,
 *                  0, u64 GPU address, the rows without gaps}
 * Kinds of memory: DD_MEM_*. Flags of a texture: DD_TEX_*.
 *
 * The textures come last, when the queues are idle: the first level of those
 * the draws read in the fragment stage or drew into. One that was drawn once
 * and is read for many frames still has what its readers saw. */
enum { DD_TAG_REC = 1, DD_TAG_MEM, DD_TAG_PRESENT, DD_TAG_TEX }; /* in the file, as all here */
enum {
    DD_MEM_INDEX = 1, DD_MEM_VERTEX, DD_MEM_UBO,
    DD_MEM_SAMPLER,        /* a sampler descriptor */
    DD_MEM_UBO_UPDATE = 5, /* bytes written by a record, at buffer + offset */
    DD_MEM_SSBO = 6,
    DD_MEM_INDIRECT = 7,
    DD_MEM_TEXTURE = 8,   /* a texture descriptor, as the GPU reads it */
    DD_MEM_SAME = 0x100, /* flag: without the bytes, as they are those of the last entry
                            with this address and size */
};
enum {
    DD_TEX_FINI = 1,   /* finalized */
    DD_TEX_GONE = 2,   /* not there any more, or another one */
    DD_TEX_FAILED = 4, /* could not be read */
    DD_TEX_FULL = 8,   /* DD_TEX_TOTAL was used up */
};

#define DD_BUF (2u << 20) /* one write to the card; the game waits for each */
#define DD_FILE_MAX (512ull << 20)
#define DD_IDX_MAX (64u << 10) /* of a draw's indices, */
#define DD_VB_MAX (256u << 10) /* of its vertices in one buffer, */
#define DD_UBO_MAX (64u << 10) /* of one uniform or storage buffer */
#define DD_TEX_MAX 512u
#define DD_TEX_BYTES (8u << 20)    /* of a texture, */
#define DD_TEX_TOTAL (48ull << 20) /* of all */
#define DD_TEX_SMALL (1u << 20)    /* up to this they come first */
/* No present may take longer, or the dump ends: with much CPU-uncached
   memory to read it can, and the game's present gives up after 20 s. */
#define DD_PRESENT_TICKS (8ull * 19200 * 1000)
#define DD_STICKS_FRAMES 2u /* N of the draw_dump_sticks setting */

typedef struct {
    uint32_t queue, op;
    uint64_t present, record;
} DdRec;

typedef struct {
    uint32_t kind;     /* DD_MEM_* */
    uint32_t slot;
    uint64_t addr;     /* the GPU's */
    uint32_t size;
    uint32_t stride;
    int32_t first;     /* the first vertex */
    uint32_t queue;    /* from 1 */
} DdMem;

/* What was last written for an address. */
#define DD_SEEN 4096u /* a power of two */
typedef struct {
    uint64_t addr, size, hash, present;
} DdSeen;

typedef struct {
    uint32_t slot, w, h, fmt;
    uint64_t gpu;
    uint64_t last; /* its last use, by g_dd.tex_seq */
    bool big;      /* over DD_TEX_SMALL */
} DdTex;

/* What led to the event a dump waits for, such as the writes into a texture
   whose first reader starts it: the lines of the last DD_RING records that are
   REC_WRITES. */
#define DD_RING_TEXT 152u /* a line, cut to this */
#define DD_RING 2048u     /* lines */
typedef struct {
    DdRec rec;
    char text[DD_RING_TEXT];
} DdRing;

enum { DD_NEW, DD_ARMED, DD_RUNS, DD_OFF };
enum { DD_AT_PRESENT, DD_ON_KEPT, DD_ON_SHADER, DD_ON_SIZE, DD_ON_STICKS };
static struct {
    uint8_t state; /* DD_NEW: the file was not looked for yet */
    uint8_t trig;
    /* The request. */
    uint64_t from, frames; /* from: DD_AT_PRESENT, and later the first present */
    uint64_t key;
    uint32_t w, h;
    uint64_t not_before;
    /* Written before the start. */
    DdRing *ring;
    uint32_t ring_n;   /* so many so far */
    uint8_t pad_told;  /* DD_ON_STICKS: 1 the controllers can be read, 2 they cannot */
    /* Kept from the arming on: what is bound to each queue's vertex buffer
       slots. */
    struct {
        uint64_t addr, size;
        uint32_t stride, divisor;
    } vb[NVN_MAX_QUEUES][16];
    /* The dump. */
    FILE *f;
    bool failed;
    uint8_t *buf;
    uint32_t used;     /* bytes in buf */
    uint8_t *ibuf;     /* a draw's indices */
    DdSeen *seen;
    uint64_t to;       /* the last present */
    uint64_t t0;       /* tick of the last present */
    uint64_t bytes, recs, draws;
    DdTex tex[DD_TEX_MAX];
    uint32_t ntex;
    uint64_t tex_seq;
} g_dd;

static char g_dd_request[O2N_PATH_MAX + 32]; /* the file, "" for the setting */

/* The record extras follow the state above. */
static void dd_rx_update(void)
{
    const bool armed = g_dd.state == DD_ARMED, runs = g_dd.state == DD_RUNS;
    const bool watch = armed && (g_dd.ring || g_dd.trig == DD_ON_SHADER || g_dd.trig == DD_ON_SIZE);
    rx_set(RX_DD_VB, armed || runs);
    rx_set(RX_DD, runs || watch);
}

static void dd_flush(void)
{
    const uint32_t n = g_dd.used;
    g_dd.used = 0;
    if (!n || g_dd.failed) {
        return;
    }
    if (fwrite(g_dd.buf, n, 1, g_dd.f) == 1 && fflush(g_dd.f) == 0) {
        fsync(fileno(g_dd.f)); /* it stays if the game crashes later */
    } else {
        O2N_ERR("NVN draw dump: the card did not take a part of it; the dump ends here");
        g_dd.failed = true;
    }
}

/* Appends n bytes at p to the file, through the buffer. */
static void dd_put(const void *p, uint32_t n)
{
    for (const uint8_t *s = p; n && !g_dd.failed;) {
        const uint32_t room = DD_BUF - g_dd.used, part = n < room ? n : room;
        memcpy(g_dd.buf + g_dd.used, s, part);
        s += part;
        n -= part;
        g_dd.used += part;
        if (part == room) {
            dd_flush();
        }
    }
}

/* An entry of a header and n bytes of data. */
static void dd_entry(uint32_t tag, const void *hdr, uint32_t hdr_size, const void *data, uint32_t n)
{
    static const uint8_t zero[4];
    const uint32_t len = (hdr_size + n + 3) & ~3u;
    dd_put((const uint32_t[2]){tag, len}, 8);
    dd_put(hdr, hdr_size);
    dd_put(data, n);
    dd_put(zero, len - hdr_size - n);
    g_dd.bytes += 8 + len;
}

static void dd_text(const DdRec *rec, const char *text)
{
    dd_entry(DD_TAG_REC, rec, sizeof(*rec), text, (uint32_t)strlen(text));
}

static DdRec dd_rec(const NvnQueueHost *q, uint32_t op)
{
    return (DdRec){queue_index(q) + 1, op, g_presents_seen, q->records};
}

/* Whether the dump has these bytes of this address already. Memory is looked
   at once a present, as the CPU seldom writes between draws and reads from
   CPU-uncached memory are slow; so the hash also goes by 8 bytes. */
static bool dd_known(uint64_t addr, const uint8_t *p, uint32_t size)
{
    DdSeen *s = &g_dd.seen[((addr >> 4) ^ (addr >> 20) ^ size) & (DD_SEEN - 1)];
    const bool there = s->addr == addr && s->size == size;
    if (there && s->present == g_presents_seen) {
        return true;
    }
    uint64_t hash = 0xcbf29ce484222325ull; /* FNV-1a */
    uint32_t at = 0;
    for (uint64_t w; at + 8 <= size; at += 8) {
        memcpy(&w, p + at, 8);
        hash = (hash ^ w) * 0x100000001b3ull;
    }
    for (; at < size; at++) {
        hash = (hash ^ p[at]) * 0x100000001b3ull;
    }
    const bool same = there && s->hash == hash;
    *s = (DdSeen){addr, size, hash, g_presents_seen};
    return same;
}

/* Writes the size bytes at a GPU address, which the CPU has at p. NULL: it
   cannot read them, and the entry says 0 bytes. */
static void dd_mem_at(const NvnQueueHost *q, uint32_t kind, uint32_t slot, uint64_t addr,
                      const void *p, uint32_t size, uint32_t stride, int32_t first)
{
    size = p ? size : 0;
    DdMem m = {kind, slot, addr, size, stride, first, queue_index(q) + 1};
    if (size >= 64 && dd_known(addr, p, size)) {
        m.kind |= DD_MEM_SAME;
        size = 0;
    }
    dd_entry(DD_TAG_MEM, &m, sizeof(m), p, size);
}

static void dd_mem(const NvnQueueHost *q, uint32_t kind, uint32_t slot, uint64_t addr,
                   uint32_t size, uint32_t stride, int32_t first)
{
    dd_mem_at(q, kind, slot, addr, addr && size ? cap_cpu(addr, size) : NULL, size, stride, first);
}

/* A draw reads or writes this texture, which is to be read at the end. The
   one used longest ago makes room. */
static void dd_tex_add(uint32_t slot)
{
    const NvnTexHost *const h = slot ? nvn_tex_host(slot) : NULL;
    const bool image = h && h->ok && !h->buffer;
    if (!image) {
        return;
    }
    const uint64_t now = ++g_dd.tex_seq;
    DdTex *old = g_dd.tex;
    for (DdTex *t = g_dd.tex; t < g_dd.tex + g_dd.ntex; t++) {
        if (t->slot == slot && t->w == h->width && t->h == h->height && t->fmt == h->format) {
            t->last = now;
            return;
        }
        old = t->last < old->last ? t : old;
    }
    if (g_dd.ntex < DD_TEX_MAX) {
        old = &g_dd.tex[g_dd.ntex++];
    }
    *old = (DdTex){.slot = slot, .w = h->width, .h = h->height, .fmt = h->format, .gpu = h->gpu,
                   .last = now};
}

static uint32_t texels(uint32_t slot, bool read, const NvnView *view, const NvnCopyRegion *rg,
                       const void *src, void *dst, uint64_t raw_src, uint64_t raw_len, void *raw);

/* The entry of a texture. */
typedef struct {
    uint32_t slot, w, rows, h, fmt, bw, bh, bpb, full_w, full_h, flags, zero;
    uint64_t gpu;
} DdTexHdr;

/* The block size of its format in a DdTexHdr; bpb 0: not known. */
static void dd_tex_block(DdTexHdr *hd, const O2nNvnFormat *f)
{
    hd->bw = hd->bh = 1;
    hd->bpb = f ? o2n_dk_format_block(f->image, &hd->bw, &hd->bh) : 0;
}

/* Writes one texture's first level, as much of it as fits DD_TEX_BYTES and
   *left. True: it was read. */
static bool dd_texture(const DdTex *t, uint8_t *buf, uint64_t *left)
{
    const NvnTexHost *h = nvn_tex_host(t->slot);
    const O2nNvnFormat *f = o2n_nvn_format(t->fmt);
    DdTexHdr hd = {.slot = t->slot, .w = t->w, .h = t->h, .fmt = t->fmt, .gpu = t->gpu};
    dd_tex_block(&hd, f);
    const uint64_t row = (uint64_t)((t->w + hd.bw - 1) / hd.bw) * hd.bpb;
    uint64_t total = 0;
    bool can = false;
    if (h && h->ok && h->width == t->w && h->height == t->h && h->format == t->fmt &&
        h->gpu == t->gpu) {
        hd.full_w = h->full_w;
        hd.full_h = h->full_h;
        hd.flags = h->fini ? DD_TEX_FINI : 0;
        /* A copy from depth, a multisampled or a 3D texture to a buffer can
           fault. */
        can = buf && row && !(f->flags & O2N_FMT_DEPTH) && h->samples <= 1 &&
              h->target != NVN_TARGET_3D;
    } else {
        hd.flags = DD_TEX_GONE;
    }
    if (can && *left < row) {
        hd.flags |= DD_TEX_FULL;
    } else if (can) {
        const uint64_t cap = (*left < DD_TEX_BYTES ? *left : DD_TEX_BYTES) / row;
        const uint64_t all = (t->h + hd.bh - 1) / hd.bh, blocks = cap < all ? cap : all;
        const uint64_t rows = blocks * hd.bh < t->h ? blocks * hd.bh : t->h;
        const NvnCopyRegion r = {0, 0, 0, (int32_t)t->w, (int32_t)rows, 1};
        if (blocks && texels(t->slot, true, NULL, &r, NULL, buf, 0, 0, NULL) == 0) {
            hd.rows = (uint32_t)rows;
            total = blocks * row;
            *left -= total;
        } else {
            hd.flags |= DD_TEX_FAILED;
        }
    }
    dd_entry(DD_TAG_TEX, &hd, sizeof(hd), buf, (uint32_t)total);
    return total != 0;
}

/* Small textures first, or a few targets of a frame's size would take all of
   DD_TEX_TOTAL from an effect's noise or mask. Then the last used first: the
   interface is drawn last, and is what a viewer saw. */
static int dd_tex_order(const void *a, const void *b)
{
    const DdTex *x = a, *y = b;
    if (x->big != y->big) {
        return x->big ? 1 : -1;
    }
    return x->last > y->last ? -1 : x->last < y->last;
}

/* The bytes of the first level of a texture that draws read. */
static uint64_t dd_tex_size(const DdTex *t)
{
    DdTexHdr hd;
    dd_tex_block(&hd, o2n_nvn_format(t->fmt));
    const uint64_t across = (t->w + hd.bw - 1) / hd.bw, down = (t->h + hd.bh - 1) / hd.bh;
    return across * down * hd.bpb;
}

static void dd_texels(void)
{
    const uint32_t n = g_dd.ntex;
    if (!n || g_dd.failed) {
        return;
    }
    for (const NvnQueueHost *q = g_nvn.queues; q < g_nvn.queues + NVN_MAX_QUEUES; q++) {
        if (q->q) {
            dkQueueWaitIdle(q->q); /* what they drew is in the textures then */
        }
    }
    for (uint32_t i = 0; i < n; i++) {
        g_dd.tex[i].big = dd_tex_size(&g_dd.tex[i]) > DD_TEX_SMALL;
    }
    qsort(g_dd.tex, n, sizeof(g_dd.tex[0]), dd_tex_order);
    uint32_t read = 0;
    uint64_t left = DD_TEX_TOTAL;
    uint8_t *const room = malloc(DD_TEX_BYTES);
    for (const DdTex *t = g_dd.tex; t < g_dd.tex + n; t++) {
        read += dd_texture(t, room, &left) ? 1 : 0;
    }
    free(room);
    O2N_INFO("NVN draw dump: it has the contents of %u textures, of %u that its draws read",
             read, n);
}

/* No dump any more: the memory for it goes back. */
static void dd_off(void)
{
    void *const mem[] = {g_dd.buf, g_dd.ibuf, g_dd.seen, g_dd.ring};
    g_dd.state = DD_OFF;
    g_dd.f = NULL;
    g_dd.buf = NULL;
    g_dd.ibuf = NULL;
    g_dd.seen = NULL;
    g_dd.ring = NULL;
    dd_rx_update(); /* the replay leaves the records alone from here on */
    for (uint32_t i = 0; i < sizeof(mem) / sizeof(mem[0]); i++) {
        free(mem[i]);
    }
}

static void dd_close(void)
{
    dd_flush(); /* the records are safe, whatever reading the textures does */
    dd_texels();
    dd_flush();
    const bool closed = fclose(g_dd.f) == 0;
    dd_off();
    O2N_INFO("NVN draw dump: %s %lu records with %lu draws, %lu KiB, from present %lu to %lu, in "
             "%s/draw-dump.bin",
             closed && !g_dd.failed ? "wrote" : "could not write all of", LU(g_dd.recs),
             LU(g_dd.draws), LU(g_dd.bytes >> 10), LU(g_dd.from), LU(g_dd.to), o2n_log_dir());
}

/* Writes what the ring kept of the time before the dump, oldest first, and
   drops it. Returns how many entries. */
static uint32_t dd_ring_write(void)
{
    const uint32_t end = g_dd.ring_n;
    uint32_t n = 0;
    if (g_dd.ring) {
        n = end < DD_RING ? end : DD_RING;
    }
    for (uint32_t left = n; left; left--) {
        const DdRing *const e = &g_dd.ring[(end - left) % DD_RING];
        char line[DD_RING_TEXT + 16];
        o2n_snprintf(line, sizeof(line), "before start: %s", e->text);
        dd_text(&e->rec, line);
    }
    return n;
}

/* Starts the dump, at present n. */
static void dd_start(uint64_t n)
{
    g_dd.ibuf = malloc(DD_IDX_MAX);
    g_dd.buf = malloc(DD_BUF);
    g_dd.seen = calloc(DD_SEEN, sizeof(*g_dd.seen));
    const bool memory = g_dd.ibuf && g_dd.buf && g_dd.seen;
    g_dd.f = memory ? log_fopen("draw-dump.bin", "wb") : NULL;
    if (!g_dd.f) {
        O2N_ERR("NVN draw dump: left out: it got no memory, or no file");
        dd_off();
        return;
    }
    if (g_dd_request[0]) { /* a request is good for one dump */
        remove(g_dd_request);
    }
    /* The frames count from the present that was asked for. */
    const uint64_t first = g_dd.trig == DD_AT_PRESENT ? g_dd.from : n;
    g_dd.from = n;
    g_dd.to = first + g_dd.frames;
    g_dd.t0 = armGetSystemTick();
    g_dd.state = DD_RUNS;
    dd_put("O2NDRAW1", 8);
    const uint32_t before = dd_ring_write();
    dd_rx_update(); /* it looks at the ring too */
    free(g_dd.ring);
    g_dd.ring = NULL;
    O2N_INFO("NVN draw dump: runs from present %lu on; before it stand %u writes and program "
             "binds from earlier",
             LU(n), before);
}

/* Whether the dump waits for an event of this kind, which counts by now. */
static bool dd_waits(uint32_t trig)
{
    return g_dd.state == DD_ARMED && g_dd.trig == trig && g_presents_seen >= g_dd.not_before;
}

/* target_view: the game draws into a texture it has finalized. Before the
   first present that is the self-test. */
static void dd_kept(uint32_t slot, const NvnTexHost *h)
{
    const bool wanted = g_presents_seen && dd_waits(DD_ON_KEPT);
    if (!wanted) {
        return;
    }
    O2N_INFO("NVN draw dump: texture %u (%ux%u, NVN format 0x%x) is drawn into after the game "
             "finalized it",
             slot, h->width, h->height, h->format);
    dd_start(g_presents_seen);
}

/* The newest entry of a controller kind's ring, by its sampling number: *n.
   NULL: none has been written. */
static const HidNpadCommonStateAtomicStorage *dd_newest(const HidNpadCommonLifo *l, uint64_t *n)
{
    const HidNpadCommonStateAtomicStorage *found = NULL;
    *n = 0;
    for (const HidNpadCommonStateAtomicStorage *e = l->storage; e < l->storage + 17; e++) {
        const uint64_t k = __atomic_load_n(&e->sampling_number, __ATOMIC_ACQUIRE);
        if (k && k >= *n) {
            *n = k;
            found = e;
        }
    }
    return found;
}

/* Whether all of `buttons` are down on one kind of controller: 1 or 0 (none
   are on one that is not connected). -1: it has no state, or the newest one
   was written again while it was read (its number is another then). */
static int dd_down(const HidNpadCommonLifo *l, uint64_t buttons)
{
    uint64_t n;
    const HidNpadCommonStateAtomicStorage *const e = dd_newest(l, &n);
    if (!e) {
        return -1;
    }
    const uint64_t now = __atomic_load_n(&e->state.buttons, __ATOMIC_ACQUIRE);
    const uint32_t attr = __atomic_load_n(&e->state.attributes, __ATOMIC_ACQUIRE);
    if (__atomic_load_n(&e->sampling_number, __ATOMIC_ACQUIRE) != n) {
        return -1;
    }
    return (attr & HidNpadAttribute_IsConnected) && (now & buttons) == buttons;
}

/* Whether a controller (players 1 to 8 and handheld; Pro Controller, handheld,
   two Joy-Con) has both sticks pressed in: 1 or 0, or -1 if none can be read.
   From the game's HID shared memory, laid out as libnx's HidSharedMemory. */
static int dd_sticks_in(void)
{
    enum { PADS = 9, KINDS = 3 };
    _Static_assert(sizeof(HidSharedMemory) == O2N_HID_SHMEM_SIZE, "HID shared memory size");
    const uintptr_t at = (uintptr_t)__atomic_load_n(&g_o2n_hid_shmem, __ATOMIC_ACQUIRE);
    if (!at) {
        return -1;
    }
    const HidNpadSharedMemoryEntry *const pads = ((const HidSharedMemory *)at)->npad.entries;
    int best = -1;
    for (uint32_t i = 0; i < PADS * KINDS && best < 1; i++) {
        const HidNpadInternalState *const pad = &pads[i / KINDS].internal_state;
        const HidNpadCommonLifo *const kind[KINDS] = {&pad->full_key_lifo, &pad->handheld_lifo,
                                                      &pad->joy_dual_lifo};
        const int down = dd_down(kind[i % KINDS], HidNpadButton_StickL | HidNpadButton_StickR);
        best = down > best ? down : best;
    }
    return best;
}

/* What a request file asks for. */
typedef struct {
    int trig; /* DD_AT_PRESENT..., -1: it has none of the forms */
    unsigned long from, frames, w, h, not_before;
    unsigned long long key;
} DdAsk;

static DdAsk dd_ask(const char *text)
{
    DdAsk a = {.trig = -1};
    /* Each form has a word of its own, so at most one fits. */
    if (sscanf(text, " after %lu frames %lu", &a.from, &a.frames) == 2) {
        a.trig = DD_AT_PRESENT;
    } else if (sscanf(text, " on kept frames %lu", &a.frames) == 1) {
        a.trig = DD_ON_KEPT;
    } else if (sscanf(text, " on sticks frames %lu", &a.frames) == 1) {
        a.trig = DD_ON_STICKS;
    } else if (sscanf(text, " on shader %llx frames %lu", &a.key, &a.frames) == 2) {
        a.trig = a.key ? DD_ON_SHADER : -1;
    } else if (sscanf(text, " on size %lux%lu frames %lu", &a.w, &a.h, &a.frames) == 3) {
        a.trig = a.w && a.h ? DD_ON_SIZE : -1;
    }
    if (!a.frames) {
        a.trig = -1;
    }
    /* For a size or a shader the game also uses earlier, as in its loads. */
    const char *late = a.trig > DD_AT_PRESENT ? strstr(text, " after ") : NULL;
    if (late && sscanf(late, " after %lu", &a.not_before) != 1) {
        a.not_before = 0;
    }
    return a;
}

/* Reads a request into g_dd. False: it is none. */
static bool dd_parse(const char *text)
{
    const DdAsk a = dd_ask(text);
    switch (a.trig) {
    case DD_AT_PRESENT:
        O2N_INFO("NVN draw dump: will write presents %lu to %lu", a.from, a.from + a.frames);
        break;
    case DD_ON_KEPT:
        O2N_INFO("NVN draw dump: waits until the game draws into a texture that it had finalized, "
                 "and then takes %lu presents",
                 a.frames);
        break;
    case DD_ON_SHADER:
        O2N_INFO("NVN draw dump: waits until shader %016llx is drawn with, and then takes %lu "
                 "presents",
                 a.key, a.frames);
        break;
    case DD_ON_SIZE:
        O2N_INFO("NVN draw dump: waits for the first write into a texture of %lux%lu, then takes "
                 "%lu presents",
                 a.w, a.h, a.frames);
        break;
    case DD_ON_STICKS:
        O2N_INFO("NVN draw dump: waits for both sticks to be clicked together, and then takes %lu "
                 "presents",
                 a.frames);
        break;
    default:
        O2N_ERR("NVN draw dump: no dump: %s has none of the forms \"after M frames N\", \"on kept "
                "frames N\", \"on shader <16 hex digits> frames N\", \"on size WxH frames N\", "
                "\"on sticks frames N\" (all but the first may end in \"after M\")",
                g_dd_request);
        return false;
    }
    if (a.not_before) {
        O2N_INFO("NVN draw dump: before present %lu the trigger is ignored", a.not_before);
    }
    g_dd.trig = (uint8_t)a.trig;
    g_dd.from = a.from;
    g_dd.frames = a.frames;
    g_dd.key = a.key;
    g_dd.w = (uint32_t)a.w;
    g_dd.h = (uint32_t)a.h;
    g_dd.not_before = a.not_before;
    return true;
}

/* At the first present: looks for a request. */
static void dd_arm(void)
{
    g_dd.state = DD_OFF;
    snprintf(g_dd_request, sizeof(g_dd_request), "%s/%s", g_game_dir, O2N_DRAWDUMP_NAME);
    FILE *f = g_game_dir[0] ? fopen(g_dd_request, "r") : NULL;
    if (!f) {
        snprintf(g_dd_request, sizeof(g_dd_request), "%s", O2N_DRAWDUMP_FILE);
        f = fopen(g_dd_request, "r");
    }
    if (f) {
        char text[96];
        text[fread(text, 1, sizeof(text) - 1, f)] = 0;
        fclose(f);
        if (!dd_parse(text)) {
            return;
        }
        /* Not for the sticks: what the player sees was drawn long before, and
           each write until then would cost the time to write its line. */
        if (g_dd.trig != DD_AT_PRESENT && g_dd.trig != DD_ON_STICKS) {
            g_dd.ring = calloc(DD_RING, sizeof(*g_dd.ring)); /* NULL: without */
        }
    } else {
        g_dd_request[0] = 0;
        if (!g_o2n_gfx.draw_dump_sticks) {
            return;
        }
        g_dd.trig = DD_ON_STICKS;
        g_dd.frames = DD_STICKS_FRAMES;
        O2N_INFO("NVN draw dump: draw_dump_sticks is on: clicking both sticks together dumps the "
                 "%u presents after it",
                 DD_STICKS_FRAMES);
    }
    g_dd.state = DD_ARMED;
}

/* DD_ON_STICKS, at present n. */
static void dd_sticks(uint64_t n)
{
    const int in = dd_sticks_in();
    if (in >= 0 && g_dd.pad_told != 1) {
        g_dd.pad_told = 1;
        O2N_INFO("NVN draw dump: watches the controllers since present %lu", LU(n));
    } else if (in < 0 && !g_dd.pad_told && n >= 600) {
        O2N_ERR("NVN draw dump: the sticks cannot start it: at present %lu the game's HID shared "
                "memory (%s) still has no controller state that can be read",
                LU(n), g_o2n_hid_shmem ? "mapped" : "not mapped");
        g_dd.pad_told = 2;
    }
    if (in > 0) {
        O2N_INFO("NVN draw dump: present %lu: both sticks were clicked", LU(n));
        dd_start(n);
    }
}

/* At each present of the game, its n-th. */
static void dd_present(uint64_t n)
{
    g_dd.t0 = armGetSystemTick();
    if (g_dd.state == DD_NEW) {
        dd_arm();
    }
    if (g_dd.state == DD_ARMED) {
        if (g_dd.trig == DD_AT_PRESENT && n >= g_dd.from) {
            dd_start(n);
        } else if (g_dd.trig == DD_ON_STICKS && n >= g_dd.not_before) {
            dd_sticks(n);
        }
    }
    if (g_dd.state == DD_RUNS) {
        dd_entry(DD_TAG_PRESENT, &n, sizeof(n), NULL, 0);
        if (g_dd.failed || n >= g_dd.to || g_dd.bytes >= DD_FILE_MAX) {
            dd_close();
        }
    }
    dd_rx_update();
}

/* What a record is to the diagnostics. */
enum {
    REC_WRITES = 1, /* it writes memory, or chooses what writes it */
    REC_DRAWS = 2,
    REC_LOOKS = 4,  /* it only changes how later draws look or where in their targets they
                       reach: no matter for what memory they write */
};
static const uint8_t k_rec_is[OP_COUNT] = {
    [OP_PROGRAM] = REC_WRITES,        [OP_IMAGE] = REC_WRITES,
    [OP_RENDER_TARGETS] = REC_WRITES, [OP_RESOLVE] = REC_WRITES,
    [OP_CLEAR_COLOR] = REC_WRITES,    [OP_CLEAR_DS] = REC_WRITES,
    [OP_CLEAR_TEX] = REC_WRITES,      [OP_CLEAR_BUF] = REC_WRITES,
    [OP_COPY_BUF] = REC_WRITES,       [OP_COPY_B2T] = REC_WRITES,
    [OP_COPY_T2B] = REC_WRITES,       [OP_COPY_T2T] = REC_WRITES,
    [OP_DISPATCH] = REC_WRITES,       [OP_DISPATCH_INDIRECT] = REC_WRITES,

    [OP_DRAW] = REC_DRAWS,            [OP_DRAW_IDX] = REC_DRAWS,
    [OP_DRAW_INDIRECT] = REC_DRAWS,   [OP_DRAW_IDX_INDIRECT] = REC_DRAWS,
    [OP_MULTI_DRAW_COUNT] = REC_DRAWS,

    [OP_STATE] = REC_LOOKS,           [OP_MULTISAMPLE] = REC_LOOKS,
    [OP_BLEND] = REC_LOOKS,           [OP_COLOR] = REC_LOOKS,
    [OP_CHMASK] = REC_LOOKS,          [OP_DEPTH_STENCIL] = REC_LOOKS,
    [OP_STENCIL] = REC_LOOKS,         [OP_DEPTH_BOUNDS] = REC_LOOKS,
    [OP_DEPTH_RANGES] = REC_LOOKS,    [OP_SCISSORS] = REC_LOOKS,
    [OP_POLYGON] = REC_LOOKS,         [OP_POLY_OFFSET] = REC_LOOKS,
    [OP_PRIM_RESTART] = REC_LOOKS,    [OP_PATCH_SIZE] = REC_LOOKS,
    [OP_SAMP_POOL] = REC_LOOKS,       [OP_SEP_SAMPLER] = REC_LOOKS,
};

static bool rec_is(uint32_t op, uint32_t what)
{
    return op < OP_COUNT && (k_rec_is[op] & what);
}

/* DD_ON_SIZE: whether the texture has the size. */
static bool dd_size_is(uint32_t slot)
{
    const NvnTexHost *h = slot ? nvn_tex_host(slot) : NULL;
    return h && h->width == g_dd.w && h->height == g_dd.h;
}

/* And whether the record writes into one that has. */
static bool dd_writes_size(uint32_t op, const void *pl)
{
    uint32_t slot = 0; /* what a copy or clear writes */
    switch (op) {
    case OP_COPY_B2T:
        slot = ((const RecCopyB2T *)pl)->dst.tex;
        break;
    case OP_COPY_T2T:
        slot = ((const RecCopyT2T *)pl)->dst.tex;
        break;
    case OP_CLEAR_TEX:
        slot = ((const RecClearTex *)pl)->dst.tex;
        break;
    case OP_IMAGE: {
        const NvnRegEntry *e = handle_reg(op, ((const RecHandle *)pl)->handle);
        slot = e ? e->slot : 0;
        break;
    }
    case OP_RENDER_TARGETS: {
        const RecRenderTargets *r = pl;
        bool any = dd_size_is(r->depth.tex);
        for (uint32_t i = 0; !any && i < r->ncolor && i < 8; i++) {
            any = dd_size_is(r->color[i].tex);
        }
        return any;
    }
    }
    return dd_size_is(slot); /* 0: none */
}

/* Whether a loaded program has a shader of that key. */
static bool prog_has_key(uint32_t slot, uint64_t key)
{
    const NvnProgHost *p = nvn_prog_host(slot);
    if (!p || p->state != 1) {
        return false;
    }
    uint32_t i = 0;
    while (i < p->n && !(p->sh[i] && p->sh[i]->key == key)) {
        i++;
    }
    return i < p->n;
}

/* DD_ON_SHADER: whether the vertex or the fragment program has the key. */
static bool dd_shader_bound(const NvnReplayState *rs)
{
    return prog_has_key(rs->prog.gfx[DkStage_Vertex], g_dd.key) ||
           prog_has_key(rs->prog.gfx[DkStage_Fragment], g_dd.key);
}

/* The present gate (o2n/pgate.h) chose for a record of a frame that is not
   shown whether it runs. The dump says so for each REC_WRITES record, and
   for a draw if it is not as for the one marked last on its queue. While the
   dump waits, the line in the ring gets it. */
static uint8_t g_dd_fate[NVN_MAX_QUEUES]; /* the last mark: 0 none, 1 runs, 2 left out */

static void dd_gate(const NvnQueueHost *q, uint32_t op, bool dropped)
{
    const uint32_t qi = queue_index(q);
    const bool writes = rec_is(op, REC_WRITES);
    if (g_dd.state == DD_ARMED && g_dd.ring && g_dd.ring_n && writes) {
        DdRing *e = &g_dd.ring[(g_dd.ring_n - 1) % DD_RING];
        if (e->rec.queue == qi + 1 && e->rec.record == q->records) {
            const char *mark = dropped ? " [not shown: left out]" : " [not shown: runs]";
            const size_t n = strlen(mark) + 1, at = strlen(e->text), max = DD_RING_TEXT - n;
            memcpy(e->text + (at < max ? at : max), mark, n);
        }
        return;
    }
    const uint8_t fate = dropped ? 2 : 1;
    if (g_dd.state != DD_RUNS || qi >= NVN_MAX_QUEUES ||
        !(writes || (rec_is(op, REC_DRAWS) && g_dd_fate[qi] != fate))) {
        return;
    }
    g_dd_fate[qi] = fate;
    const DdRec rec = dd_rec(q, op);
    dd_text(&rec, dropped ? "present gate: frame not shown: left out"
                          : "present gate: frame not shown: runs");
}

/* Keeps what is bound for vertices (RX_DD_VB). */
static void dd_vb(const NvnQueueHost *q, uint32_t op, const void *pl)
{
    const uint32_t qi = queue_index(q);
    if (qi < NVN_MAX_QUEUES && op == OP_VBUF) {
        const RecBuffer *const r = pl;
        if (r->slot < 16) {
            g_dd.vb[qi][r->slot].addr = r->addr;
            g_dd.vb[qi][r->slot].size = r->size;
        }
    } else if (qi < NVN_MAX_QUEUES && op == OP_VSTREAM) {
        const RecWords *r = pl; /* two words a slot, as DkVtxBufferState */
        for (uint32_t i = 0; i < 16; i++) {
            const bool set = i < r->n;
            g_dd.vb[qi][i].stride = set ? r->words[2 * i] : 0;
            g_dd.vb[qi][i].divisor = set ? r->words[2 * i + 1] : 0;
        }
    }
}

/* The dump waits: is it this record? If not it may go into the ring. */
static void dd_watch(const NvnQueueHost *q, uint32_t op, const void *pl, uint32_t size)
{
    if (g_presents_seen && dd_waits(DD_ON_SIZE) && dd_writes_size(op, pl)) {
        O2N_INFO("NVN draw dump: something wrote to a texture of %ux%u (%s)",
                 g_dd.w, g_dd.h, op_name(op));
        dd_start(g_presents_seen);
        return;
    }
    if (g_dd.ring && rec_is(op, REC_WRITES)) {
        DdRing *e = &g_dd.ring[g_dd.ring_n++ % DD_RING];
        e->rec = dd_rec(q, op);
        CapText t = {e->text, sizeof(e->text), 0};
        cap_text_add(&t, "%s: ", op_name(op));
        cap_format(t.s + t.len, t.size - t.len, op, pl, size);
        return;
    }
    if (dd_waits(DD_ON_SHADER) && rec_is(op, REC_DRAWS) && op != OP_MULTI_DRAW_COUNT &&
        dd_shader_bound(&q->rs)) {
        dd_start(g_presents_seen);
    }
}

/* The rows a draw reads from its vertex buffers: vertices, or instances
   before the divisor. None if hi < lo. */
typedef struct {
    int64_t lo, hi;
} DdRows;

/* Writes a draw's indices and finds its vertices. */
static DdRows dd_indices(const NvnQueueHost *q, const RecDrawIdx *r)
{
    const uint32_t size = index_size(r->type);
    const uint64_t all = (uint64_t)r->count * size;
    const uint32_t bytes = all < DD_IDX_MAX ? (uint32_t)all : DD_IDX_MAX;
    const uint8_t *ib = bytes ? cap_cpu(r->ib, bytes) : NULL;
    dd_mem_at(q, DD_MEM_INDEX, size, r->ib, ib, bytes, 0, r->base_vertex);
    if (!ib) {
        return (DdRows){0, -1};
    }
    memcpy(g_dd.ibuf, ib, bytes); /* CPU-uncached memory is read much faster like this */
    uint32_t lo = UINT32_MAX, hi = 0;
    for (uint32_t i = 0; i < bytes / size; i++) {
        const uint32_t ix = index_at(g_dd.ibuf, size, i);
        lo = ix < lo ? ix : lo;
        hi = ix > hi ? ix : hi;
    }
    if (lo > hi) {
        return (DdRows){0, -1};
    }
    return (DdRows){(int64_t)lo + r->base_vertex, (int64_t)hi + r->base_vertex};
}

static DdRows dd_instances(uint32_t base, uint32_t n)
{
    return (DdRows){base, (int64_t)base + (n ? n : 1) - 1};
}

/* The rows of each bound vertex buffer. */
static void dd_vertices(const NvnQueueHost *q, DdRows vertices, DdRows instances)
{
    for (uint32_t slot = 0; slot < 16; slot++) {
        const uint64_t addr = g_dd.vb[queue_index(q)][slot].addr;
        const uint64_t size = g_dd.vb[queue_index(q)][slot].size;
        const uint32_t stride = g_dd.vb[queue_index(q)][slot].stride;
        const uint32_t divisor = g_dd.vb[queue_index(q)][slot].divisor;
        DdRows rows = vertices;
        if (divisor) { /* an instance reads row base + instance / divisor */
            rows.lo = instances.lo;
            rows.hi = instances.lo + (instances.hi - instances.lo) / divisor;
        }
        if (!addr || !stride || rows.lo < 0 || rows.hi < rows.lo) {
            continue;
        }
        const uint64_t off = (uint64_t)rows.lo * stride;
        uint64_t n = (uint64_t)(rows.hi - rows.lo + 1) * stride;
        if (off >= size) {
            continue;
        }
        n = n < DD_VB_MAX ? n : DD_VB_MAX;
        n = n < size - off ? n : size - off;
        dd_mem(q, DD_MEM_VERTEX, slot, addr + off, (uint32_t)n, stride, (int32_t)rows.lo);
    }
}

/* A uniform or storage buffer, if one is bound. */
static void dd_buffer(const NvnQueueHost *q, uint32_t kind, uint32_t slot, const uint64_t b[2])
{
    if (b[0] && b[1]) {
        dd_mem(q, kind, slot, b[0], b[1] < DD_UBO_MAX ? (uint32_t)b[1] : DD_UBO_MAX, 0, 0);
    }
}

/* Notes the textures of a draw for the end. */
static void dd_draw_textures(const NvnReplayState *rs)
{
    const NvnProgHost *p = nvn_prog_host(rs->prog.gfx[DkStage_Fragment]);
    const uint32_t n = p && p->state == 1 ? p->n : 0;
    for (uint32_t i = 0; i < n; i++) {
        const NvnShader *s = p->sh[i];
        const uint32_t ntex = s && s->dk_stage == DkStage_Fragment ? s->ntex : 0;
        for (uint32_t k = 0; k < ntex; k++) {
            const uint32_t slot = s->tex[k].slot;
            const uint64_t handle = rs->bound.tex[NVN_STAGE_FRAGMENT][slot & 31];
            if (handle && !(slot & O2N_PACK_TEX_FROM_IMAGE)) {
                const NvnRegEntry *e = handle_reg(OP_TEXTURE, handle);
                dd_tex_add(e ? e->slot : 0);
            }
        }
    }
    for (uint32_t i = 0; rs->rt.set && i < rs->rt.last.ncolor; i++) {
        dd_tex_add(rs->rt.last.color[i].tex);
    }
}

/* What a draw reads. */
static void dd_draw(const NvnQueueHost *q, uint32_t op, const void *pl)
{
    DdRows vertices = {0, -1}, instances = {0, -1};
    if (op == OP_DRAW) {
        const RecDraw *r = pl;
        vertices = (DdRows){r->first, (int64_t)r->first + r->count - 1};
        instances = dd_instances(r->base_instance, r->instances);
    } else if (op == OP_DRAW_IDX) {
        const RecDrawIdx *r = pl;
        vertices = dd_indices(q, r);
        instances = dd_instances(r->base_instance, r->instances);
    } else {
        /* The GPU may still write these: the CPU sees them as they are now. So
           there are no counts to take vertices by. */
        const bool indexed = op == OP_DRAW_IDX_INDIRECT;
        dd_mem(q, DD_MEM_INDIRECT, indexed, ((const RecDrawIndirect *)pl)->indirect,
               indexed ? 20 : 16, 0, 0);
    }
    dd_vertices(q, vertices, instances);
    for (uint32_t i = 0; i < 2 * 16; i++) { /* NVN's stages 0 and 1: vertex, fragment */
        const uint32_t stage = i / 16, slot = i % 16;
        dd_buffer(q, DD_MEM_UBO, stage << 8 | slot, q->rs.bound.ubo[stage][slot]);
        dd_buffer(q, DD_MEM_SSBO, stage << 8 | slot, q->rs.bound.ssbo[stage][slot]);
    }
    dd_draw_textures(&q->rs);
    g_dd.draws++;
}

/* The descriptor id of a pool {address, count}. */
static void dd_desc(const NvnQueueHost *q, uint32_t kind, uint32_t slot, const uint64_t pool[2],
                    uint32_t id)
{
    if (pool[0] && id < pool[1]) {
        dd_mem(q, kind, slot, pool[0] + id * 32u, 32, 0, 0);
    }
}

/* Each record replayed while RX_DD is set. */
static void dd_record(const NvnQueueHost *q, uint32_t op, const void *pl, uint32_t size)
{
    const uint32_t qi = queue_index(q);
    if (qi < NVN_MAX_QUEUES && !q->rs.unshown) {
        g_dd_fate[qi] = 0;
    }
    dd_vb(q, op, pl);
    if (g_dd.state == DD_ARMED) {
        dd_watch(q, op, pl, size);
    }
    if (g_dd.state != DD_RUNS) {
        return;
    }
    if (armGetSystemTick() - g_dd.t0 > DD_PRESENT_TICKS) {
        O2N_ERR("NVN draw dump: %lu is the present where dumping had taken more than %llu s; it "
                "ends without reading the textures back, as the game gives a present up after 20 s",
                LU(g_presents_seen), DD_PRESENT_TICKS / (19200ull * 1000));
        g_dd.ntex = 0;
        dd_close();
        return;
    }
    char line[224];
    CapText t = {line, sizeof(line), 0};
    cap_text_add(&t, "%s: ", op_name(op));
    cap_format(line + t.len, sizeof(line) - t.len, op, pl, size);
    const DdRec rec = dd_rec(q, op);
    dd_text(&rec, line);
    g_dd.recs++;
    if (op == OP_UPDATE_UBO && size >= sizeof(RecUpdateUbo)) {
        const RecUpdateUbo *r = pl;
        const uint32_t there = size - (uint32_t)sizeof(*r);
        dd_mem_at(q, DD_MEM_UBO_UPDATE, 0, r->ubo + r->off, r->data,
                  r->size < there ? r->size : there, 0, 0);
    } else if (op == OP_TEXTURE) {
        const RecHandle *r = pl;
        dd_desc(q, DD_MEM_SAMPLER, r->slot, q->rs.bound.samp_pool,
                (uint32_t)(r->handle >> 20) & 0xFFFu);
        dd_desc(q, DD_MEM_TEXTURE, r->slot, q->rs.bound.tex_pool, (uint32_t)r->handle & 0xFFFFFu);
    } else if (rec_is(op, REC_DRAWS) && op != OP_MULTI_DRAW_COUNT) {
        dd_draw(q, op, pl);
    }
}

/* --- flight recorder (diagnostic) ---------------------------------------------------
 *
 * For each of the first FR_QUEUES queues a ring of the newest FR_N records.
 * Three things print from it: the report about a dead GPU channel, the one
 * about a stall, and the destination-alpha capture. To keep it cheap, an
 * entry is only the address of the record in the game's command memory, and
 * the contents are fetched for the printout; by then the game may have
 * written over them, in which case they are left out. The printouts are info
 * lines, so without those in the log nothing is recorded (RX_FR). */
#define FR_QUEUES 4u
#define FR_N 32768u         /* a power of two; the GPU can be ten lists behind, 17600 records */
#define FR_FAULT_MAX 24000u /* the most a report lists of what the GPU had not finished */
#define FR_DUMP_MAX 1600u   /* the most any other list has */
#define FR_ADDR_MASK 0xFFFFFFFFFFFFull /* the 48 bits an address has */
typedef struct {
    uint64_t at_op; /* the op over the 48 bits of the payload's address; 0: free */
    uint16_t size;  /* of the payload */
    uint16_t index; /* the low bits of the record's number */
    uint32_t w0;    /* the payload's first word, 0 without a payload */
} FrEntry;
_Static_assert(sizeof(FrEntry) == 16, "4 in a cache line: more of them slows all records");
_Static_assert(O2N_NVN_REC_MAX - 8 <= UINT16_MAX, "size");
static FrEntry g_fr[FR_QUEUES][FR_N];

static inline FrEntry *fr_at(uint32_t qi, uint64_t rec)
{
    return &g_fr[qi][rec % FR_N];
}

/* For each record. Inlined, as a call would be a good part of what a record
   costs that is taken the short way (un_short). */
static inline __attribute__((always_inline)) void fr_put(const NvnQueueHost *q, uint32_t op,
                                                         const void *pl, uint32_t size)
{
    const uint32_t qi = queue_index(q);
    if (qi >= FR_QUEUES) {
        return;
    }
    const uint64_t at = (uint64_t)((uintptr_t)pl + (uintptr_t)g_rec_delta);
    *fr_at(qi, q->records) = (FrEntry){
        .at_op = (uint64_t)op << 48 | (at & FR_ADDR_MASK),
        .size = (uint16_t)size,
        .index = (uint16_t)q->records,
        .w0 = size ? *(const uint32_t *)pl : 0,
    };
}

/* Record rec of queue qi. 0: it is not there (any more). 1: its op, its size
   and the first *kept bytes of its payload, up to cap. 2: only op and size,
   the game has written over it. */
static int fr_get(uint32_t qi, uint64_t rec, uint32_t *op, uint32_t *size, uint8_t *buf,
                  uint32_t cap, uint32_t *kept)
{
    const FrEntry *e = fr_at(qi, rec);
    if (e->index != (uint16_t)rec || !e->at_op) {
        return 0;
    }
    *op = (uint32_t)(e->at_op >> 48);
    *size = e->size;
    *kept = 0;
    /* The header {op, size with header} is still in front of it? */
    const uint64_t at = e->at_op & FR_ADDR_MASK;
    const uint32_t n = e->size < cap ? e->size : cap;
    if (at < 8 || !o2n_gate_readable(at - 8, 8ull + n)) {
        return 2;
    }
    const uint8_t *pl = (const uint8_t *)(uintptr_t)at;
    uint32_t hdr[2], w0 = 0;
    memcpy(hdr, pl - 8, sizeof(hdr));
    memcpy(&w0, pl, e->size ? sizeof(w0) : 0);
    if (hdr[0] != *op || hdr[1] != e->size + 8u || w0 != e->w0) {
        return 2;
    }
    memcpy(buf, pl, n);
    *kept = n;
    return 1;
}

/* The descriptor of a texture or image bind, as the GPU has it now in the
   pool bound to the queue. One with all words 0 is an image at address 0 to
   the GPU. The watchdog's thread comes here too, so not by tic_words, which
   keeps its last answer for the service thread. */
static void fr_desc_log(const NvnQueueHost *q, uint64_t rec, uint64_t handle)
{
    static const uint32_t k_zeros[8];
    const uint32_t id = (uint32_t)handle & 0xFFFFFu;
    const uint64_t pool = q->rs.bound.tex_pool[0], n = q->rs.bound.tex_pool[1];
    const uint32_t *const w =
        pool && id < n ? (const uint32_t *)gpu_cpu_any(pool + id * 32ull, 32) : NULL;
    char what[192];
    if (!w) {
        o2n_snprintf(what, sizeof(what), ": cannot be read (its pool: 0x%lx, %lu ids)",
                     LU(pool), LU(n));
    } else if (!memcmp(w, k_zeros, sizeof(k_zeros))) {
        o2n_snprintf(what, sizeof(what), ": nothing in it but zeros");
    } else {
        /* Width, height and depth are kept less 1. */
        o2n_snprintf(what, sizeof(what),
                     " names the image at 0x%lx: header kind %u, size %ux%ux%u, its words %08x "
                     "%08x %08x %08x %08x %08x %08x %08x",
                     LU(tic_addr(w)), w[2] >> 21 & 7u, (w[4] & 0xFFFFu) + 1, (w[5] & 0xFFFFu) + 1,
                     (w[5] >> 16 & 0x3FFFu) + 1, w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7]);
    }
    O2N_INFO("NVN fr q%u #%lu   descriptor %u%s", queue_index(q) + 1, LU(rec), id, what);
}

/* Logs record rec of q if the ring still has it. */
static void fr_line(const NvnQueueHost *q, uint64_t rec, bool writes)
{
    const uint32_t qi = queue_index(q);
    uint8_t pl[512] = {0};
    uint32_t op, size, kept;
    const int got = fr_get(qi, rec, &op, &size, pl, sizeof(pl), &kept);
    if (!got || (writes && rec_is(op, REC_LOOKS))) {
        return;
    }
    if (got == 2) {
        O2N_INFO("NVN fr q%u #%lu %s: its %u bytes are gone, as the game wrote other commands "
                 "there",
                 qi + 1, LU(rec), op_name(op), size);
        return;
    }
    char text[200];
    cap_format(text, sizeof(text), op, pl, kept);
    O2N_INFO("NVN fr q%u #%lu %s%s: %s", qi + 1, LU(rec), op_name(op),
             kept < size ? " (truncated)" : "", text);
    if (op == OP_IMAGE || op == OP_TEXTURE || op == OP_SEP_TEXTURE) {
        fr_desc_log(q, rec, ((const RecHandle *)pl)->handle);
    }
}

/* Logs the records lo to hi of queue qi that are still there, the last max
   of them; with writes without those that are REC_LOOKS. */
static void fr_dump_range(uint32_t qi, uint64_t lo, uint64_t hi, const char *why, uint32_t max,
                          bool writes)
{
    if (qi >= FR_QUEUES || lo > hi) {
        return;
    }
    const NvnQueueHost *const q = &g_nvn.queues[qi];
    const uint64_t newest = q->records;
    if (newest >= FR_N && lo <= newest - FR_N) {
        lo = newest - FR_N + 1;
    }
    lo = lo ? lo : 1; /* records count from 1 */
    hi = hi < newest ? hi : newest;
    if (hi - lo + 1 > max) {
        lo = hi - max + 1;
    }
    O2N_INFO("NVN flight recorder: queue %u records %lu-%lu (%s)%s", qi + 1, LU(lo), LU(hi), why,
             writes ? "; records that only set state left out" : "");
    for (uint64_t rec = lo; rec <= hi; rec++) {
        fr_line(q, rec, writes);
    }
}

static void fr_dump(uint32_t qi, uint64_t lo, uint64_t hi, const char *why)
{
    fr_dump_range(qi, lo, hi, why, FR_DUMP_MAX, false);
}

/* For a GPU fault, which can be some submits behind: 4096 records up to hi. */
static void fr_dump_writes(uint32_t qi, uint64_t hi, const char *why)
{
    fr_dump_range(qi, 1, hi, why, 4096, true);
}

/* --- diagnostic frames ----------------------------------------------------------------
 *
 * The pass summaries, readbacks and captures below run on some frames only,
 * with the diagnostics setting: their files can stop the game for seconds.
 * They count from the present at which the game had registered its first
 * image, which is where its 3D work starts, or from PASS_FIRST_LATEST if it
 * had none by then (a title screen can do without). */
#define PASS_FIRST_LATEST 600u
static uint64_t g_pass_first; /* 0: not yet */

/* gpu_readback (profile, off): the readbacks and the periodic frames, that
   is a readback with crops (rb-<k>.bin), the summaries, a capture without
   shadow maps and G-buffer, and a screen dump (screen-<4+k>.bmp). A 3D
   picture may be broken only in some places of the game, and the number of
   draws does not tell a scene from a menu, so there are DIAG_MAX of them,
   after the title's menus. Off, as they put thousands of texel copies into
   the game's lists, which can stop the GPU (docs/architecture.md,
   Diagnostics). */
#define DIAG_MAX 10u     /* so many frames, */
#define DIAG_EVERY 600u  /* so far apart, */
#define DIAG_FIRST 3000u /* the first so many presents after the first image */
static bool g_readback;

BOOT_OPTION(o2n_nvn_set_readback, bool, g_readback)

/* The number, from 1, of the periodic frame that begins with present n; 0:
   none does. */
static uint32_t diag_index(uint64_t n)
{
    if (!g_o2n_gfx.diagnostics || !g_readback || !g_pass_first ||
        n < g_pass_first + DIAG_FIRST) {
        return 0;
    }
    const uint64_t since = n - g_pass_first - DIAG_FIRST, k = since / DIAG_EVERY + 1;
    return since % DIAG_EVERY == 0 && k <= DIAG_MAX ? (uint32_t)k : 0;
}

/* --- pass summary (diagnostic) -----------------------------------------------------
 *
 * A line for each pass, from one bind of render targets to the next, on the
 * first PASS_QUEUES queues, and one for the frame: for PASS_FRAMES frames
 * from the first image on, and for the frames that are read back. The
 * picture probe looks at the same frames. */
#define PASS_QUEUES 4u
#define PASS_FRAMES 3u
#define PASS_MAX_LINES 400u /* a frame */
typedef struct {
    bool open;
    uint32_t ncolor;
    RecTarget color[8], depthrt;
    uint32_t tex, w, h, fmt;  /* colour 0 */
    uint32_t depth;           /* the depth texture */
    uint32_t tw, th;          /* the size of colour 0, or of the depth target if there is none */
    int32_t vw, vh;           /* the first viewport, -1: none yet */
    uint32_t draws, clears, dispatches, copies;
    uint64_t skipped0;        /* the queue's skipped draws before */
    uint32_t vp_over;         /* draws with a viewport that ends outside tw x th, */
    int32_t over_w, over_h;   /* and the farthest such end */
    uint32_t nimg, img_id[4]; /* images its dispatches had bound */
    uint32_t ntin, tin_id[4]; /* textures they and its first draw had */
} PassSum;
static PassSum g_pass[PASS_QUEUES];
static bool g_pass_on;
static uint32_t g_pass_lines, g_pass_count;

/* Whether the frame after this present is one of those. */
static bool pass_frame(uint64_t after_present)
{
    if (!g_pass_first || !g_o2n_gfx.diagnostics || after_present < g_pass_first) {
        return false;
    }
    const uint64_t since = after_present - g_pass_first;
    return since < PASS_FRAMES || since == 300 || since == 1200 || diag_index(after_present) != 0;
}

/* --- pass readback (diagnostic) ---------------------------------------------------
 *
 * With gpu_readback, on the frames 300 and 1200 presents after the first
 * image and on the periodic ones: which pass is the first to write black, or
 * nothing? At the end of each pass a grid of texels of its targets, inside
 * its first viewport, is copied to memory, and logged once the GPU is past
 * that. For a pass of one or two draws also of the textures and images it
 * used. */
#define RB_GRID 4u
#define RB_SAMPLES (RB_GRID * RB_GRID)
#define RB_STRIDE 16u /* bytes for a texel */
#define RB_MAX 192u   /* targets of a frame */
#define RB_SIZE (RB_MAX * RB_SAMPLES * RB_STRIDE)
#define RB_NONE 0xEE /* what the memory is filled with: the copy did not write there */
_Static_assert(RB_SIZE % 0x1000u == 0, "a memory block");
enum { RB_TARGET, RB_DEPTH, RB_IMAGE, RB_INPUT };
typedef struct {
    uint16_t q, pass;
    uint32_t tex, w, h, sw, sh, fmt; /* w, h: of the level; sw, sh: what was looked at */
    bool depth;
    uint8_t level;
    uint16_t layer;
    uint8_t kind; /* RB_* */
} RbEnt;
static DkMemBlock g_rb;
static bool g_rb_failed;
static uint32_t g_rb_state; /* 0 none, 1 the frame is replayed, 2 the GPU works on it */
static uint64_t g_rb_frame, g_rb_ready_at;
static RbEnt g_rb_ent[RB_MAX];
static uint32_t g_rb_n;
static bool g_rb_full; /* there were more */
static DkFence g_rb_fence[PASS_QUEUES];
static bool g_rb_fenced[PASS_QUEUES];

/* On the periodic frames also a crop, texel for texel, from the middle of the
   viewport, for as many as fit. All go to rb-<k>.bin: {"O2RB", 1, entries,
   0}, 16 words for each entry (rb_crops_write), the texels. The launcher's
   main thread writes the file (o2n/diagfile.h) from g_rbc, so while it does
   there are no new crops. */
#define RB_CROP_W 128u
#define RB_CROP_H 64u
#define RB_CROP_SIZE (3u << 20) /* a frame of 50 passes has about 2.3 MiB */
typedef struct {
    uint32_t off, size;      /* its texels in the block */
    uint32_t bpp;
    uint32_t cw, ch, x0, y0; /* its size, and where in the target it is from */
} RbCrop;
static bool g_rbc_failed, g_rbc_on;
static uint32_t g_rb_k; /* the frame's diag_index */
static uint32_t g_rbc_used;
static RbCrop g_rbc_ent[RB_MAX];
static DkMemBlock g_rbc;
/* The file on its way to the launcher's thread: its frame, the bytes of
   texels, the header with the entries, and the pieces it is written from. */
static uint64_t g_rb_df_frame;
static uint32_t g_rb_df_used;
static uint32_t g_rb_hdr[4 + RB_MAX * 16];
static O2nDiagSeg g_rb_seg[1 + RB_MAX];
static O2nDiagFile g_rb_df;
/* The block for the crops, if there is memory. On the runtime's heap: in the
   GPU arena it could lie behind a big-scratch queue, whose memory would then
   not go back with the queue. */
static void rb_crop_block(void)
{
    DkMemBlockMaker mk;
    dkMemBlockMakerDefaults(&mk, g_nvn.dev, RB_CROP_SIZE);
    mk.storage = memalign(DK_MEMBLOCK_ALIGNMENT, RB_CROP_SIZE);
    g_rbc = mk.storage ? memblock_create(&mk) : NULL;
    if (!g_rbc) {
        free(mk.storage);
        g_rbc_failed = true;
        O2N_INFO("NVN: pass readback: could not get %u MiB for the crops, so there are grids alone",
                 RB_CROP_SIZE >> 20);
    }
}

/* The frame to come is read back, if none is under way. */
static void rb_arm(uint64_t frame)
{
    if (g_rb_failed || g_rb_state) {
        return;
    }
    if (!g_rb) {
        DkMemBlockMaker mk;
        dkMemBlockMakerDefaults(&mk, g_nvn.dev, RB_SIZE);
        g_rb = memblock_create(&mk);
        g_rb_failed = !g_rb;
    }
    if (g_rb_failed) {
        ONCE("NVN: pass readback: there is no memory block for it, so none is made");
        return;
    }
    if (g_rbc_on && !g_rbc && !g_rbc_failed) {
        rb_crop_block();
    }
    memset(dkMemBlockGetCpuAddr(g_rb), RB_NONE, RB_SIZE);
    memset(g_rbc_ent, 0, sizeof(g_rbc_ent));
    memset(g_rb_fenced, 0, sizeof(g_rb_fenced));
    g_rb_frame = frame;
    g_rb_full = false;
    g_rb_n = g_rbc_used = 0;
    g_rb_state = 1; /* the frame's passes are copied */
}

static bool target_view(const RecTarget *t, DkImageView *v);

/* Copies cw x ch texels at x, y to gpu, rows without gaps. */
static void rb_copy(NvnQueueHost *q, const DkImageView *v, uint32_t x, uint32_t y, uint32_t cw,
                    uint32_t ch, DkGpuAddr gpu)
{
    const DkImageRect from = {x, y, v->layerOffset, cw, ch, 1};
    const DkCopyBuf to = {gpu, 0, 0};
    dkCmdBufCopyImageToBuffer(q->cb, v, &from, &to, 0);
}

/* The bytes of a texel, 0 for a format with blocks of more than one. */
static uint32_t texel_bytes(uint32_t format)
{
    const O2nNvnFormat *f = o2n_nvn_format(format);
    uint32_t bw = 0, bh = 0;
    const uint32_t bytes = f ? o2n_dk_format_block(f->image, &bw, &bh) : 0;
    return bw == 1 && bh == 1 ? bytes : 0;
}

/* The crop of entry g_rb_n. */
static void rb_crop(NvnQueueHost *q, const RbEnt *e, const DkImageView *v)
{
    const uint32_t bpp = texel_bytes(e->fmt);
    const uint32_t cw = e->sw < RB_CROP_W ? e->sw : RB_CROP_W;
    const uint32_t ch = e->sh < RB_CROP_H ? e->sh : RB_CROP_H;
    const uint32_t bytes = cw * ch * bpp, room = (bytes + 255) & ~255u;
    if (!bpp || g_rbc_used + room > RB_CROP_SIZE) {
        return;
    }
    const uint32_t x = (e->sw - cw) / 2, y = (e->sh - ch) / 2;
    rb_copy(q, v, x, y, cw, ch, dkMemBlockGetGpuAddr(g_rbc) + g_rbc_used);
    g_rbc_ent[g_rb_n] = (RbCrop){g_rbc_used, bytes, bpp, cw, ch, x, y};
    g_rbc_used += room;
}

/* The part of a target's side that a pass draws to: the viewport's, if it is
   one. */
static uint32_t rb_side(uint32_t side, int32_t viewport)
{
    return viewport > 0 && (uint32_t)viewport < side ? (uint32_t)viewport : side;
}

/* Entry number n for texture h of target rt, seen through v. */
static RbEnt rb_entry(const NvnTexHost *h, const RecTarget *rt, const DkImageView *v,
                      uint8_t kind)
{
    RbEnt e = {.tex = rt->tex, .fmt = h->format, .kind = kind, .depth = kind == RB_DEPTH};
    e.level = (uint8_t)v->mipLevelOffset;
    e.layer = (uint16_t)v->layerOffset;
    e.w = level_side(h->width, v->mipLevelOffset);
    e.h = level_side(h->height, v->mipLevelOffset);
    return e;
}

/* Copies from the target rt, of this kind, at the end of a pass of queue qi
   with a viewport of vw x vh. False: not possible. */
static bool rb_target(NvnQueueHost *q, uint32_t qi, uint32_t pass, const RecTarget *rt,
                      uint8_t kind, int32_t vw, int32_t vh)
{
    const NvnTexHost *const h = rt->tex ? nvn_tex_host(rt->tex) : NULL;
    const bool image = h && h->ok && !h->buffer && h->width && h->height;
    DkImageView v;
    if (!image || !target_view(rt, &v)) {
        return false;
    }
    g_rb_full |= g_rb_n == RB_MAX;
    if (g_rb_n == RB_MAX) {
        return false;
    }
    RbEnt *const e = &g_rb_ent[g_rb_n];
    *e = rb_entry(h, rt, &v, kind);
    e->q = (uint16_t)(qi + 1);
    e->pass = (uint16_t)pass;
    e->sw = rb_side(e->w, vw);
    e->sh = rb_side(e->h, vh);
    /* The middle of each of the grid's fields. */
    DkGpuAddr to = dkMemBlockGetGpuAddr(g_rb) + (DkGpuAddr)g_rb_n * RB_SAMPLES * RB_STRIDE;
    for (uint32_t row = 0; row < RB_GRID; row++) {
        for (uint32_t col = 0; col < RB_GRID; col++) {
            rb_copy(q, &v, (2 * col + 1) * e->sw / (2 * RB_GRID),
                    (2 * row + 1) * e->sh / (2 * RB_GRID), 1, 1, to);
            to += RB_STRIDE;
        }
    }
    if (g_rbc && g_rbc_on) {
        rb_crop(q, e, &v);
    }
    g_rb_n++;
    return true;
}

/* The pass p of queue qi has ended. */
static void rb_pass(uint32_t qi, const PassSum *p, uint32_t pass)
{
    NvnQueueHost *q = &g_nvn.queues[qi];
    if (g_rb_state != 1 || !(p->draws || p->nimg || p->ntin) || !q->cb) {
        return;
    }
    dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
    const uint32_t before = g_rb_n;
    for (uint32_t i = 0; i < p->ncolor && i < 8; i++) {
        rb_target(q, qi, pass, &p->color[i], RB_TARGET, p->vw, p->vh);
    }
    rb_target(q, qi, pass, &p->depthrt, RB_DEPTH, p->vw, p->vh);
    const uint32_t used = p->draws <= 2 ? p->nimg + p->ntin : 0; /* fullscreen work */
    for (uint32_t i = 0; i < used; i++) {
        const bool image = i < p->nimg;
        const NvnRegEntry *e = image ? nvn_reg_find_image(p->img_id[i])
                                     : nvn_reg_find(false, p->tin_id[i - p->nimg]);
        if (e) {
            const RecTarget rt = {e->slot, 0, e->view};
            rb_target(q, qi, pass, &rt, image ? RB_IMAGE : RB_INPUT, 0, 0);
        }
    }
    if (g_rb_n != before) {
        g_rb_fenced[qi] = true;
        dkCmdBufSignalFence(q->cb, &g_rb_fence[qi], true);
    }
}
/* The launcher's thread is through with the file. */
static void rb_crops_done(O2nDiagFile *file, bool ok)
{
    O2N_INFO("NVN rb: %s, the 1:1 crops of frame %lu (%u KiB; up to %ux%u from the middle of each "
             "first viewport): %s",
             file->path, LU(g_rb_df_frame), g_rb_df_used >> 10, RB_CROP_W, RB_CROP_H,
             ok ? "written" : "could not be written whole");
}

/* The crops of the frame read back, as a file: a header with 16 words for
   each entry, then the texels of each. */
static void rb_crops_write(void)
{
    enum { HEAD = 4, WORDS = 16 };
    _Static_assert(sizeof(g_rb_hdr) == (HEAD + RB_MAX * WORDS) * sizeof(uint32_t), "its size");
    O2nDiagFile *const d = &g_rb_df;
    const uint32_t n = g_rbc_on && g_rbc && g_rb_k ? g_rb_n : 0;
    if (!n || o2n_diagfile_busy(d)) {
        return;
    }
    const uint32_t head[HEAD] = {0x5242324fu /* "O2RB" */, 1, n, 0};
    memcpy(g_rb_hdr, head, sizeof(head));
    g_rb_seg[0] = (O2nDiagSeg){g_rb_hdr, (HEAD + (uint64_t)n * WORDS) * sizeof(uint32_t)};
    d->size = g_rb_seg[0].size;
    const uint8_t *const block = dkMemBlockGetCpuAddr(g_rbc);
    for (uint32_t i = 0; i < n; i++) {
        const RbEnt *const e = &g_rb_ent[i];
        const RbCrop *const c = &g_rbc_ent[i];
        const uint32_t w[WORDS] = {e->q, e->pass, e->tex, e->fmt, e->kind, e->level,
                                   e->layer, e->w, e->h, e->sw, e->sh, c->bpp,
                                   c->cw, c->ch, c->x0, c->y0};
        memcpy(&g_rb_hdr[HEAD + i * WORDS], w, sizeof(w));
        g_rb_seg[1 + i] = (O2nDiagSeg){block + c->off, c->size};
        d->size += c->size;
    }
    d->segs = g_rb_seg;
    d->nsegs = 1 + n;
    d->done = rb_crops_done; /* it reads the next two */
    g_rb_df_frame = g_rb_frame;
    g_rb_df_used = g_rbc_used;
    o2n_snprintf(d->path, sizeof(d->path), "%s/rb-%u.bin", o2n_log_dir(), g_rb_k);
    if (!o2n_diagfile_post(d)) {
        O2N_ERR("NVN rb: frame %lu: no %s: too many diagnostic files wait to be written",
                LU(g_rb_frame), d->path);
    }
}

static const char *rb_kind(uint8_t k)
{
    static const char *const names[] = {[RB_TARGET] = "colour", [RB_DEPTH] = "depth",
                                        [RB_IMAGE] = "image", [RB_INPUT] = "input"};
    return names[k <= RB_INPUT ? k : RB_TARGET];
}

/* The bytes a texel has in the grid at b: the smallest power of two after
   which nothing was written in any of them. */
static uint32_t rb_bpp(const volatile uint8_t *b)
{
    uint32_t used = 0; /* the bytes up to the last one that was written */
    for (uint32_t i = 0; i < RB_SAMPLES * RB_STRIDE; i++) {
        if (b[i] != RB_NONE && i % RB_STRIDE >= used) {
            used = i % RB_STRIDE + 1;
        }
    }
    uint32_t bpp = 1;
    while (bpp < used) {
        bpp *= 2;
    }
    return bpp;
}

static bool rb_same(const volatile uint8_t *a, const volatile uint8_t *b, uint32_t n)
{
    while (n && a[n - 1] == b[n - 1]) {
        n--;
    }
    return !n;
}

static void rb_log(const RbEnt *e, const volatile uint8_t *grid)
{
    static const uint8_t zeros[RB_STRIDE];
    bool any = false;
    for (uint32_t i = 0; i < RB_SAMPLES * RB_STRIDE && !any; i++) {
        any = grid[i] != RB_NONE;
    }
    if (!any) {
        O2N_INFO("NVN rb q%u pass %u %s tex %u (level %u layer %u, %ux%u fmt 0x%x): not "
                 "copied",
                 e->q, e->pass, rb_kind(e->kind), e->tex, e->level, e->layer, e->w, e->h, e->fmt);
        return;
    }
    const uint32_t bpp = rb_bpp(grid), show = bpp < 8 ? bpp : 8;
    const volatile uint8_t *value[3]; /* the first 3 different texels */
    uint32_t nvalue = 0, zero = 0;
    bool over = false;
    for (const volatile uint8_t *t = grid; t < grid + RB_SAMPLES * RB_STRIDE; t += RB_STRIDE) {
        zero += rb_same(t, zeros, bpp);
        uint32_t k = 0;
        while (k < nvalue && !rb_same(t, value[k], bpp)) {
            k++;
        }
        if (k < nvalue) {
            continue;
        }
        if (nvalue < 3) {
            value[nvalue++] = t;
        } else {
            over = true;
        }
    }
    char hex[3][40];
    for (uint32_t k = 0; k < 3; k++) {
        CapText s = {hex[k], sizeof(hex[k]), 0};
        hex[k][0] = 0;
        for (uint32_t j = 0; k < nvalue && j < show; j++) {
            cap_text_add(&s, "%02x", value[k][j]);
        }
    }
    O2N_INFO("NVN rb q%u pass %u %s tex %u (level %u layer %u, %ux%u fmt 0x%x, in %ux%u): "
             "%u B/texel; %u of %u zero; %s%u distinct: %s %s %s",
             e->q, e->pass, rb_kind(e->kind), e->tex, e->level, e->layer, e->w, e->h, e->fmt,
             e->sw, e->sh, bpp, zero, RB_SAMPLES, over ? "over " : "", nvalue, hex[0], hex[1],
             hex[2]);
}

/* At present n: logs the frame if the GPU is done with it, or after 120
   presents what there is. */
static void rb_read(uint64_t n)
{
    if (g_rb_state != 2 || n < g_rb_ready_at) {
        return;
    }
    uint32_t i = 0;
    while (i < PASS_QUEUES &&
           (!g_rb_fenced[i] || dkFenceWait(&g_rb_fence[i], 0) == DkResult_Success)) {
        i++;
    }
    const bool late = i < PASS_QUEUES;
    if (late && n < g_rb_ready_at + 120) {
        return;
    }
    if (late) {
        O2N_INFO("NVN rb: 120 presents later queue %u is still not through with the readback of "
                 "frame %lu; here is what was copied",
                 i + 1, LU(g_rb_frame));
    }
    g_rb_state = 0;
    O2N_INFO("NVN rb: frame %lu: the raw texels of %u target(s) at the end of their passes, a "
             "%ux%u grid inside the first viewport%s",
             LU(g_rb_frame), g_rb_n, RB_GRID, RB_GRID,
             g_rb_full ? "; there was no room for all targets" : "");
    const volatile uint8_t *grids = dkMemBlockGetCpuAddr(g_rb);
    for (uint32_t k = 0; k < g_rb_n; k++) {
        rb_log(&g_rb_ent[k], grids + k * RB_SAMPLES * RB_STRIDE);
    }
    rb_crops_write();
}

/* --- the passes of a diagnostic frame ----------------------------------------------- */

static void pass_log(uint32_t qi, const PassSum *p)
{
    char past[96] = "";
    if (p->vp_over) {
        snprintf(past, sizeof(past),
                 "; in %u draws the viewport was larger than the target of %ux%u (at most %dx%d)",
                 p->vp_over, p->tw, p->th, p->over_w, p->over_h);
    }
    O2N_INFO("NVN pass q%u: %u draws (%lu skipped), %u dispatches, %u clears, %u copies; tex %u "
             "(%ux%u fmt 0x%x, first of %u colour), depth tex %u, viewport %dx%d%s",
             qi + 1, p->draws, LU(g_nvn.queues[qi].skipped_draws - p->skipped0), p->dispatches,
             p->clears, p->copies, p->tex, p->w, p->h, p->fmt, p->ncolor, p->depth, p->vw, p->vh,
             past);
}

/* Ends queue qi's pass. It counts, and may be read back, without a line too. */
static void pass_flush(uint32_t qi)
{
    PassSum *const p = &g_pass[qi];
    if (!p->open) {
        return;
    }
    p->open = false;
    rb_pass(qi, p, g_pass_count++);
    if (g_pass_lines++ < PASS_MAX_LINES) {
        pass_log(qi, p);
    }
}

/* A pass with the targets r, or none: work before the frame's first bind. */
static void pass_begin(PassSum *p, const NvnQueueHost *q, const RecRenderTargets *r)
{
    memset(p, 0, sizeof(*p));
    p->open = true;
    p->vw = p->vh = -1;
    p->skipped0 = q->skipped_draws;
    if (!r) {
        return;
    }
    p->ncolor = r->ncolor;
    memcpy(p->color, r->color, (r->ncolor < 8 ? r->ncolor : 8) * sizeof(p->color[0]));
    p->depthrt = r->depth;
    p->depth = r->depth.tex;
    p->tex = r->ncolor ? r->color[0].tex : 0;
    const NvnTexHost *t = nvn_tex_host(p->tex);
    if (t) {
        p->w = t->width;
        p->h = t->height;
        p->fmt = t->format;
    }
    t = r->ncolor ? t : nvn_tex_host(p->depth);
    if (t) {
        p->tw = t->width;
        p->th = t->height;
    }
}

/* Adds the ids of n handles to a list of 4 different ones. */
static void pass_ids(uint32_t ids[4], uint32_t *count, const uint64_t *handles, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t id = (uint32_t)handles[i] & 0xFFFFFu;
        uint32_t k = 0;
        while (k < *count && ids[k] != id) {
            k++;
        }
        if (id && k == *count && k < 4) {
            ids[k] = id;
            ++*count;
        }
    }
}

static void pass_draw(PassSum *p, const NvnReplayState *rs)
{
    if (!p->draws++) {
        pass_ids(p->tin_id, &p->ntin, rs->bound.tex[1], 1); /* of the fragment stage */
    }
    if (!p->tw || !p->th) {
        return;
    }
    /* The GPU cuts a viewport off at the target, it does not scale it: what
       is drawn there is too large and in the wrong place. */
    const DkViewport *v = &rs->view.port[0];
    const int32_t right = (int32_t)(v->x + v->width + 0.5f);
    const int32_t bottom = (int32_t)(v->y + v->height + 0.5f);
    if (right <= (int32_t)p->tw && bottom <= (int32_t)p->th) {
        return;
    }
    p->vp_over++;
    if (right * bottom > p->over_w * p->over_h) {
        p->over_w = right;
        p->over_h = bottom;
    }
}

/* For each record of such a frame. */
static void pass_note(const NvnQueueHost *q, uint32_t op, const void *pl)
{
    const uint32_t qi = queue_index(q);
    if (qi >= PASS_QUEUES) {
        return;
    }
    PassSum *const p = &g_pass[qi];
    const bool begins = op == OP_RENDER_TARGETS;
    if (begins) {
        pass_flush(qi);
    }
    if (begins || !p->open) {
        pass_begin(p, q, begins ? pl : NULL);
    }
    switch (op) {
    case OP_COPY_B2T: case OP_COPY_BUF: case OP_COPY_T2B: case OP_COPY_T2T:
    case OP_CLEAR_BUF: case OP_RESOLVE:
        p->copies++;
        break;
    case OP_CLEAR_COLOR: case OP_CLEAR_DS: case OP_CLEAR_TEX:
        p->clears++;
        break;
    case OP_DISPATCH: case OP_DISPATCH_INDIRECT:
        pass_ids(p->img_id, &p->nimg, q->rs.bound.img[5], 2); /* of the compute stage */
        pass_ids(p->tin_id, &p->ntin, q->rs.bound.tex[5], 2);
        p->dispatches++;
        break;
    case OP_DRAW: case OP_DRAW_IDX: case OP_DRAW_INDIRECT: case OP_DRAW_IDX_INDIRECT:
        pass_draw(p, &q->rs);
        break;
    case OP_VIEWPORTS: {
        const RecFloats *r = pl;
        const bool first = r->n && !r->first && p->vw < 0;
        if (first) {
            p->vh = (int32_t)r->v[3];
            p->vw = (int32_t)r->v[2];
        }
        break;
    }
    }
}

/* The summaries start with what is replayed now. */
static void pass_start(void)
{
    g_pass_on = true;
    g_pass_lines = g_pass_count = 0;
    memset(g_pass, 0, sizeof(g_pass));
}

/* The frame with summaries that present n ends. The queues' last passes are
   submitted by now, so a readback finds no place left to copy from them, and
   waits for the GPU from here. (The present probe reads the picture they
   made.) */
static void pass_frame_end(uint64_t n)
{
    if (g_rb_state == 1) {
        g_rb_state = 2;
        g_rb_ready_at = n + 2;
    }
    for (uint32_t qi = 0; qi < PASS_QUEUES; qi++) {
        pass_flush(qi);
    }
    const uint32_t unlogged = g_pass_lines > PASS_MAX_LINES ? g_pass_lines - PASS_MAX_LINES : 0;
    O2N_INFO("NVN pass: frame %lu ends: %u passes (%u not logged)", LU(n), g_pass_count, unlogged);
}

/* The readback of the frame after present n, if that is one of those. */
static void pass_readback(uint64_t n)
{
    const uint64_t since = n - g_pass_first;
    const uint32_t periodic = diag_index(n);
    if (!periodic && since != 300 && since != 1200) {
        return;
    }
    /* Only a periodic one has crops, and those need their file. */
    const bool file_free = !periodic || !o2n_diagfile_busy(&g_rb_df);
    g_rb_k = periodic;
    g_rbc_on = periodic && file_free;
    if (!file_free) {
        ONCE("NVN rb: a readback has no crops: the rb file before it is not written yet");
    }
    rb_arm(n + 1);
}

/* Without an image registered by present PASS_FIRST_LATEST, the diagnostic
   frames are counted from there. */
static void pass_first_late(uint64_t n)
{
    if (g_pass_first || n < PASS_FIRST_LATEST) {
        return;
    }
    g_pass_first = n;
    if (g_o2n_gfx.diagnostics) {
        O2N_INFO("NVN pass: at present %lu no image is registered yet: the diagnostic frames "
                 "are counted from here (readbacks %u presents on%s)",
                 LU(n), DIAG_FIRST, g_readback ? "" : "; off without gpu_readback");
    }
}

/* At each present of the game, its n-th. */
static void pass_present(uint64_t n)
{
    g_presents_seen = n;
    pass_first_late(n);
    if (g_pass_on) {
        pass_frame_end(n);
    }
    rb_read(n);
    g_pass_on = pass_frame(n);
    if (g_pass_on) {
        pass_start();
        O2N_INFO("NVN pass: from here on, the passes of frame %lu", LU(n + 1));
        if (g_readback) {
            pass_readback(n);
        }
    }
}

/* --- when the frame capture runs ---------------------------------------------------- */

/* Starts one of this kind, of the frame that ends with present `frame`, in
   place of any that runs. */
static void cap_start(uint64_t frame, uint32_t kind, uint32_t max_lines)
{
    g_cap_on = true;
    g_cap_kind = kind;
    g_cap_skip = false;
    g_cap_max = max_lines;
    g_cap_lines = g_cap_records = 0;
    g_cap_frame = frame;
}

/* Ends any capture before its time. */
static void cap_stop(const char *why)
{
    g_cap_image_left = 0;
    g_cap_on = false;
    O2N_INFO("NVN cap: frame %lu ends: %u records, %u logged (%s)", LU(g_cap_frame), g_cap_records,
             g_cap_lines, why);
}

/* The replay has seen that the game registered its first image: from here
   the compute work is logged, and the passes. */
static void cap_image_start(void)
{
    const uint64_t n = g_presents_seen;
    g_cap_image_done = true;
    g_pass_first = n;
    if (!g_o2n_gfx.diagnostics) {
        O2N_INFO("NVN: first image of the game registered at present %lu (no capture or pass "
                 "summary: diagnostics are off)",
                 LU(n));
        return;
    }
    g_cap_image_left = CAP_IMAGE_FRAMES - 1;
    cap_start(0, CAP_COMPUTE, CAP_IMAGE_LINES); /* the lines are for all of its frames */
    O2N_INFO("NVN cap: first image of the game registered: here is the compute work of this frame "
             "and the next %u",
             g_cap_image_left);
    pass_start();
    O2N_INFO("NVN pass: now that a first image is registered, here are the passes of frame %lu",
             LU(n + 1));
}

static void hls_present(void);

/* The capture of the frame after present n, if there is one. */
static void cap_next(uint64_t n)
{
    const uint32_t periodic = diag_index(n);
    if (periodic) {
        cap_start(n + 1, CAP_SCENE, CAP_3D_LINES);
        O2N_INFO("NVN cap: here are the commands of frame %lu (periodic diagnostic %u), but only "
                 "of passes that draw into 1 to 3 colour targets",
                 LU(n + 1), periodic);
        return;
    }
    if (g_pass_first && n == g_pass_first + 300) {
        cap_start(n + 1, CAP_ALL, CAP_IMAGE_LINES);
        O2N_INFO("NVN cap: here are all commands of frame %lu, as 300 presents went by since a "
                 "first image was registered",
                 LU(n + 1));
        return;
    }
    for (uint32_t i = 0; i < sizeof(k_cap_at) / sizeof(k_cap_at[0]); i++) {
        if (n == k_cap_at[i]) {
            cap_start(n + 1, CAP_ALL, CAP_MAX_LINES);
            O2N_INFO("NVN cap: here are all commands of frame %lu, up to its present", LU(n + 1));
        }
    }
}

/* At each present of the game, its n-th: the capture of a frame ends, and one
   of the next may start. */
static void cap_present(uint64_t n)
{
    hls_present(); /* the destination-alpha pictures come first */
    if (g_cap_on) {
        g_cap_on = false;
        O2N_INFO("NVN cap: frame %lu ends: %u records, %u logged", LU(g_cap_frame), g_cap_records,
                 g_cap_lines);
    }
    if (g_hl == 2) {
        g_hl = 3; /* that was its frame */
    }
    if (g_cap_image_left) {
        const uint32_t so_far = g_cap_lines;
        g_cap_image_left--;
        cap_start(n + 1, CAP_COMPUTE, CAP_IMAGE_LINES);
        g_cap_lines = so_far;
        O2N_INFO("NVN cap: from here on, the compute work of frame %lu", LU(n + 1));
    } else if (g_o2n_gfx.diagnostics) {
        cap_next(n);
    }
}

/* Logs the records lo to hi of q as a capture does, from the flight recorder.
   Vertex buffer 0 is followed on the way, for the draws among them. */
static void hl_dump(const NvnQueueHost *q, uint64_t lo, uint64_t hi)
{
    const uint32_t qi = queue_index(q);
    const uint64_t oldest = q->records >= FR_N ? q->records - FR_N + 1 : 1;
    if (qi >= FR_QUEUES) {
        return;
    }
    for (uint64_t i = lo > oldest ? lo : oldest; i <= hi && cap_room(); i++) {
        uint8_t pl[512] = {0};
        uint32_t op, size, kept;
        if (fr_get(qi, i, &op, &size, pl, sizeof(pl), &kept) != 1) {
            continue;
        }
        const RecBuffer *b = (const RecBuffer *)pl;
        const RecWords *w = (const RecWords *)pl;
        if (op == OP_VBUF && !b->slot) {
            g_cap_vb = b->addr;
            g_cap_vb_size = b->size;
        } else if (op == OP_VSTREAM && w->n) {
            g_cap_vb_stride = w->words[0];
        }
        cap_log(q, i, op, pl, kept);
    }
}

/* Whether slot is a texture of one of the game's windows. */
static bool window_tex(uint32_t slot)
{
    for (const NvnWinHost *w = g_nvn.wins; slot && w < g_nvn.wins + NVN_MAX_WINDOWS; w++) {
        const int32_t n = !w->used                       ? 0
                          : w->ntex < NVN_WINDOW_TEXTURES ? w->ntex
                                                          : NVN_WINDOW_TEXTURES;
        for (int32_t i = 0; i < n; i++) {
            if (w->tex[i] == slot) {
                return true;
            }
        }
    }
    return false;
}

/* --- destination-alpha snapshots (diagnostic, once a run) ---------------------------
 *
 * Which draw leaves the alpha that a later blend reads? With the
 * destination-alpha capture, and only with the diagnostics setting: pictures
 * of the texture that is presented, at the first blend state into it that
 * reads its alpha or writes alpha alone, and after each draw into it from
 * there on, HLS_MAX in all; and of those draws uniform buffer 0 of the
 * vertex and fragment stages and some vertices. Once the GPU has made the
 * copies they go to hl-snap.bin: {"O2HL", 1, pictures, draws, sizeof(HlsSnap),
 * sizeof(HlsDraw), HLS_UBO, HLS_VSTRIDE}, the HlsSnaps, the HlsDraws, the
 * pictures. */
#define HLS_MAX 5u
#define HLS_LIMIT (12u << 20) /* bytes of the pictures, on the runtime's heap */
#define HLS_UBO 256u    /* bytes kept of a uniform buffer, */
#define HLS_VERTS 16u   /* vertices of a draw, */
#define HLS_VSTRIDE 64u /* and bytes of each */
/* Both go to the file as they are. */
typedef struct {
    uint64_t record;
    uint32_t off, size; /* its texels in the pictures */
    uint32_t w, h, fmt, bpp;
    uint32_t tex, layer;
} HlsSnap;
typedef struct {
    uint64_t record;
    uint32_t op;
    uint32_t stride, nverts; /* of the vertices kept */
    uint32_t count;
    uint32_t ubo_size[2];    /* vertex stage, fragment stage */
    uint8_t ubo[2][HLS_UBO];
    int64_t vertex[HLS_VERTS]; /* their numbers, below 0: none */
    uint8_t vert[HLS_VERTS][HLS_VSTRIDE];
} HlsDraw;

enum {
    HLS_WATCHING, /* for the blend state */
    HLS_TAKING,   /* the pictures */
    HLS_COPYING,  /* the GPU has not made all of them yet */
    HLS_WRITING,  /* the file (o2n/diagfile.h) */
    HLS_OVER,
};

static struct {
    uint32_t state;
    uint32_t qi;             /* the queue, */
    RecTarget rt;            /* and its target that is followed */
    DkMemBlock block;        /* the pictures, */
    void *heap;              /* and the block's memory */
    uint32_t bpp, each, cap; /* bytes of a texel, of a picture; so many fit */
    uint32_t nsnap, ndraw;
    HlsSnap snap[HLS_MAX];
    HlsDraw draw[HLS_MAX];
    DkFence copied;
    uint64_t sent;           /* the present at which that fence was sent */
    bool signalled;          /* it was seen in time */
    O2nDiagFile file;
    uint32_t hdr[8];
    O2nDiagSeg seg[3 + HLS_MAX];
} g_hls;

static void hls_free(void)
{
    if (g_hls.block) {
        dkMemBlockDestroy(g_hls.block);
    }
    free(g_hls.heap);
    g_hls.block = NULL;
    g_hls.heap = NULL;
}

/* A picture of the target as it is at this place in q's commands. */
static void hls_take(NvnQueueHost *q)
{
    const NvnTexHost *t = nvn_tex_host(g_hls.rt.tex);
    DkImageView v;
    if (g_hls.nsnap >= g_hls.cap || !t || !t->ok || !target_view(&g_hls.rt, &v)) {
        return;
    }
    const uint32_t w = level_side(t->width, v.mipLevelOffset);
    const uint32_t h = level_side(t->height, v.mipLevelOffset);
    HlsSnap *s = &g_hls.snap[g_hls.nsnap];
    *s = (HlsSnap){.record = q->records, .off = g_hls.nsnap * g_hls.each,
                   .size = w * h * g_hls.bpp, .w = w, .h = h, .fmt = t->format, .bpp = g_hls.bpp,
                   .tex = g_hls.rt.tex, .layer = v.layerOffset};
    g_hls.nsnap++;
    /* Behind the draws before it, and before those behind it. */
    dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
    rb_copy(q, &v, 0, 0, w, h, dkMemBlockGetGpuAddr(g_hls.block) + s->off);
    dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
}

/* Starts with the target queue qi has bound. One try. */
static void hls_arm(NvnQueueHost *q, uint32_t qi)
{
    g_hls.state = HLS_OVER;
    const RecTarget *rt = &g_hl_cur_target[qi];
    const NvnTexHost *t = nvn_tex_host(rt->tex);
    g_hls.bpp = t ? texel_bytes(t->format) : 0;
    if (!g_hls.bpp || !t->ok || !t->width || !t->height) {
        O2N_INFO("NVN hl: no snapshots, as texture %u, the target, is not one to copy from",
                 rt->tex);
        return;
    }
    g_hls.each = (t->width * t->height * g_hls.bpp + 255) & ~255u;
    g_hls.cap = HLS_LIMIT / g_hls.each;
    g_hls.cap = g_hls.cap < HLS_MAX ? g_hls.cap : HLS_MAX;
    if (!g_hls.cap) {
        O2N_INFO("NVN hl: no snapshots, as texture %u with its %ux%u takes more memory than they "
                 "may", rt->tex,
                 t->width, t->height);
        return;
    }
    const uint32_t size =
        (g_hls.cap * g_hls.each + DK_MEMBLOCK_ALIGNMENT - 1) & ~(DK_MEMBLOCK_ALIGNMENT - 1);
    DkMemBlockMaker mk;
    dkMemBlockMakerDefaults(&mk, g_nvn.dev, size);
    mk.storage = g_hls.heap = memalign(DK_MEMBLOCK_ALIGNMENT, size);
    if (mk.storage) {
        memset(mk.storage, RB_NONE, size);
        g_hls.block = memblock_create(&mk);
    }
    if (!g_hls.block) {
        hls_free();
        O2N_INFO("NVN hl: no snapshots, as they did not get their %u KiB", size >> 10);
        return;
    }
    g_hls.rt = *rt;
    g_hls.qi = qi;
    g_hls.nsnap = g_hls.ndraw = 0;
    g_hls.state = HLS_TAKING;
    hls_take(q);
    O2N_INFO("NVN hl: texture %u (%ux%u fmt 0x%x) is copied at record %lu of queue %u, and then "
             "again whenever something was drawn into it, %u times",
             rt->tex, t->width, t->height, t->format, LU(q->records), qi + 1, g_hls.cap - 1);
}

/* No more pictures: a fence behind them, in q's commands or on its own. */
static void hls_end(NvnQueueHost *q, bool in_stream)
{
    g_hls.state = HLS_COPYING;
    g_hls.sent = g_presents_seen;
    if (in_stream) {
        dkCmdBufSignalFence(q->cb, &g_hls.copied, true);
        return;
    }
    dkQueueSignalFence(q->q, &g_hls.copied, true);
    dkQueueFlush(q->q);
    queue_sent(q->q);
}

/* The numbers of a draw's first vertices; of an indexed one different ones,
   from its first 256 indices. */
static void hls_vertices(HlsDraw *d, uint32_t op, const void *pl)
{
    if (op != OP_DRAW_IDX) {
        const RecDraw *r = pl;
        d->count = r->count;
        d->nverts = r->count < HLS_VERTS ? r->count : HLS_VERTS;
        for (uint32_t i = 0; i < d->nverts; i++) {
            d->vertex[i] = (int64_t)r->first + i;
        }
        return;
    }
    const RecDrawIdx *r = pl;
    const uint32_t size = index_size(r->type), n = r->count < 256 ? r->count : 256;
    const uint8_t *ib = n ? cap_cpu(r->ib, (uint64_t)n * size) : NULL;
    d->count = r->count;
    for (uint32_t i = 0; ib && i < n && d->nverts < HLS_VERTS; i++) {
        const int64_t v = (int64_t)index_at(ib, size, i) + r->base_vertex;
        uint32_t k = 0;
        while (k < d->nverts && d->vertex[k] != v) {
            k++;
        }
        if (k == d->nverts) {
            d->vertex[d->nverts++] = v;
        }
    }
}

/* Up to max bytes of the uniform buffer bound at slot 0 of a stage. */
static uint32_t hls_constants(const uint64_t bound[2], uint8_t *to, uint32_t max)
{
    const uint32_t n = bound[1] < max ? (uint32_t)bound[1] : max;
    const uint8_t *from = bound[0] && n ? cap_cpu(bound[0], n) : NULL;
    if (!from) {
        return 0;
    }
    memcpy(to, from, n);
    return n;
}

/* The bytes of d's vertices in the vertex buffer the capture knows; zeros
   for one that is not all inside it. */
static void hls_vertex_bytes(HlsDraw *d)
{
    const uint32_t n = d->stride < HLS_VSTRIDE ? d->stride : HLS_VSTRIDE;
    if (!n) {
        return;
    }
    for (uint32_t i = 0; i < d->nverts; i++) {
        const uint64_t at = (uint64_t)d->vertex[i] * d->stride;
        if (d->vertex[i] < 0 || at + n > g_cap_vb_size) {
            continue;
        }
        const uint8_t *from = cap_cpu(g_cap_vb + at, n);
        if (from) {
            memcpy(d->vert[i], from, n);
        }
    }
}

/* After a draw while pictures are taken: if it was into the target, what it
   read and a picture. */
static void hls_after_draw(NvnQueueHost *q, uint32_t op, const void *pl)
{
    const uint32_t qi = queue_index(q);
    const bool ours = qi == g_hls.qi && g_hl_cur_rt[qi] == g_hls.rt.tex;
    if (!ours || g_hls.ndraw == HLS_MAX) {
        return;
    }
    HlsDraw *const d = &g_hls.draw[g_hls.ndraw++];
    *d = (HlsDraw){.record = q->records, .op = op, .stride = g_cap_vb_stride};
    for (uint32_t stage = 0; stage < 2; stage++) {
        d->ubo_size[stage] = hls_constants(q->rs.bound.ubo[stage][0], d->ubo[stage], HLS_UBO);
    }
    hls_vertices(d, op, pl);
    hls_vertex_bytes(d);
    hls_take(q);
    if (g_hls.nsnap >= g_hls.cap || g_hls.ndraw == HLS_MAX) {
        hls_end(q, true); /* no room for more */
    }
}

/* The launcher's thread is through with hl-snap.bin. */
static void hls_done(O2nDiagFile *file, bool ok)
{
    const char *const late = g_hls.signalled ? "" : " (the GPU had not signalled)";
    O2N_INFO("NVN hl: %s: %u snapshot(s) and %u draw(s) %s%s", file->path, g_hls.nsnap,
             g_hls.ndraw, ok ? "written" : "could not be written", late);
}

/* Hands the file to the launcher's main thread. False: it takes no more. */
static bool hls_write(void)
{
    const uint32_t hdr[8] = {0x4c48324fu /* "O2HL" */, 1, g_hls.nsnap, g_hls.ndraw,
                             sizeof(HlsSnap), sizeof(HlsDraw), HLS_UBO, HLS_VSTRIDE};
    memcpy(g_hls.hdr, hdr, sizeof(hdr));
    g_hls.seg[0] = (O2nDiagSeg){g_hls.hdr, sizeof(g_hls.hdr)};
    g_hls.seg[1] = (O2nDiagSeg){g_hls.snap, g_hls.nsnap * sizeof(HlsSnap)};
    g_hls.seg[2] = (O2nDiagSeg){g_hls.draw, g_hls.ndraw * sizeof(HlsDraw)};
    O2nDiagFile *d = &g_hls.file;
    d->size = g_hls.seg[0].size + g_hls.seg[1].size + g_hls.seg[2].size;
    const uint8_t *pictures = dkMemBlockGetCpuAddr(g_hls.block);
    for (uint32_t i = 0; i < g_hls.nsnap; i++) {
        g_hls.seg[3 + i] = (O2nDiagSeg){pictures + g_hls.snap[i].off, g_hls.snap[i].size};
        d->size += g_hls.snap[i].size;
    }
    o2n_snprintf(d->path, sizeof(d->path), "%s/hl-snap.bin", o2n_log_dir());
    d->segs = g_hls.seg;
    d->nsegs = 3 + g_hls.nsnap;
    d->fill = NULL;
    d->done = hls_done;
    d->ctx = NULL;
    if (o2n_diagfile_post(d)) {
        return true;
    }
    O2N_ERR("NVN hl: no room left in the queue of diagnostic files; %s is not written", d->path);
    return false;
}

/* At each present: goes on to the next state when it can. */
static void hls_present(void)
{
    bool over = false;
    switch (g_hls.state) {
    case HLS_TAKING: {
        /* The frame had fewer draws. */
        NvnQueueHost *q = &g_nvn.queues[g_hls.qi];
        over = !q->q;
        if (!over) {
            hls_end(q, false);
        }
        break;
    }
    case HLS_COPYING:
        g_hls.signalled = dkFenceWait(&g_hls.copied, 0) == DkResult_Success;
        if (g_hls.signalled || g_presents_seen >= g_hls.sent + 120) {
            g_hls.state = HLS_WRITING;
            over = !hls_write();
        }
        break;
    case HLS_WRITING:
        over = !o2n_diagfile_busy(&g_hls.file);
        break;
    default:
        break;
    }
    if (over) {
        hls_free();
        g_hls.state = HLS_OVER;
    }
}

/* The destination-alpha capture starts with the record in replay, a blend
   state. */
static void hl_start(const NvnQueueHost *q, uint32_t qi)
{
    g_hl = 2;
    g_hl_rt = g_hl_cur_rt[qi];
    O2N_INFO("NVN cap: here is the first blend that reads destination alpha (record %lu, queue %u, "
             "into colour texture %u): next come the %u records that led to it and what else this "
             "frame records for that target",
             LU(q->records), qi + 1, g_hl_rt, HL_BEFORE);
    if (g_cap_on) {
        return; /* the capture that runs logs them */
    }
    cap_start(g_presents_seen + 1, CAP_ALPHA, CAP_HL_LINES);
    hl_dump(q, q->records > HL_BEFORE ? q->records - HL_BEFORE : 1, q->records - 1);
}

/* What a blend state has to do with the target's alpha: it reads it, or it
   leaves the colour alone, as the draws of the mask do (they come before). */
enum { HL_READS = 1, HL_KEEPS_COLOUR = 2 };
static uint32_t hl_blend_use(const RecWords *r)
{
    DkBlendState b;
    _Static_assert(sizeof(b) == sizeof(r->words[0]), "a blend state in a record");
    memcpy(&b, &r->words[1], sizeof(b));
    /* The alpha factors are the third and fourth of these. */
    const uint32_t of[4] = {b.srcColorBlendFactor, b.dstColorBlendFactor, b.srcAlphaBlendFactor,
                            b.dstAlphaBlendFactor};
    uint32_t use = 0;
    for (uint32_t i = 0; i < 4; i++) {
        if (of[i] == DkBlendFactor_DstAlpha || of[i] == DkBlendFactor_InvDstAlpha) {
            use = HL_READS;
        }
    }
    if (of[0] == DkBlendFactor_Zero && of[1] == DkBlendFactor_One &&
        b.colorBlendOp == DkBlendOp_Add) {
        use |= HL_KEEPS_COLOUR;
    }
    return use;
}

/* What queue qi has bound now, of what that capture asks for: colour target 0
   and vertex buffer 0. */
static void hl_follow(uint32_t qi, uint32_t op, const void *pl)
{
    const RecRenderTargets *const targets = pl;
    const RecBuffer *const buffer = pl;
    const RecWords *const strides = pl;
    switch (op) {
    case OP_RENDER_TARGETS:
        g_hl_cur_target[qi] = targets->ncolor ? targets->color[0] : (RecTarget){0};
        g_hl_cur_rt[qi] = g_hl_cur_target[qi].tex;
        break;
    case OP_VBUF:
        if (buffer->slot == 0) {
            g_cap_vb_size = buffer->size;
            g_cap_vb = buffer->addr;
        }
        break;
    case OP_VSTREAM:
        g_cap_vb_stride = strides->n ? strides->words[0] : 0;
        break;
    default:
        break;
    }
}

/* For each record until that capture is over: looks for the blend state. */
static void hl_watch(const NvnQueueHost *q, uint32_t op, const void *pl)
{
    const uint32_t qi = queue_index(q);
    hl_follow(qi, op, pl);
    if (op != OP_BLEND || g_hl || !g_hl_cur_rt[qi]) {
        return;
    }
    const uint32_t use = hl_blend_use(pl);
    /* The pictures only in a window's texture, where the interface is drawn
       last: the targets of 3D passes get alpha alone too, and are not
       meant. */
    if (use && g_o2n_gfx.diagnostics && g_hls.state == HLS_WATCHING &&
        window_tex(g_hl_cur_rt[qi])) {
        hls_arm((NvnQueueHost *)q, qi);
    }
    if (use & HL_READS) {
        hl_start(q, qi);
    }
}

/* Does t name a depth or stencil texture? The view's format counts, where it
   has one. */
static bool target_is_depth(const RecTarget *t)
{
    const NvnTexHost *h = t->tex ? nvn_tex_host(t->tex) : NULL;
    if (!h) {
        return false;
    }
    const uint32_t format = (t->view.set & NVN_VIEW_FORMAT) ? t->view.format : h->format;
    const O2nNvnFormat *f = o2n_nvn_format(format);
    return f && (f->flags & O2N_FMT_DEPTH) != 0;
}

/* Why target_view had nothing for a texture the record names. */
static const char *no_image_why(const NvnTexHost *h)
{
    if (!h) {
        return "no such texture";
    }
    if (!h->used) {
        return "it was finalized by the game well before this command came to run";
    }
    return h->ok ? "no image could be made for the view it wants" : "its image was not made";
}

/* The images of a record's targets, for rt_bind. list points into colour: it
   stays where it was made. */
typedef struct {
    DkImageView colour[8], depth;
    const DkImageView *list[8];
    uint32_t n; /* colour targets to bind */
    bool has_depth;
} TargetViews;

/* The slot named by colour target i has no image: the bind goes without it. */
static __attribute__((noinline)) void colour_missing_log(const RecTarget *t, uint32_t i)
{
    static const NvnTexHost k_none;
    const NvnTexHost *const h = nvn_tex_host(t->tex), *const x = h ? h : &k_none;
    ONCE("NVN: no image for render target %u (texture %u, NVN format 0x%x, %ux%u, pool %u: "
         "%s); neither it nor any target after it is bound",
         i, t->tex, x->format, x->width, x->height, x->pool, no_image_why(h));
}

static __attribute__((noinline)) void not_depth_log(const RecTarget *t)
{
    static uint32_t told;
    static const NvnTexHost k_none;
    const NvnTexHost *const h = nvn_tex_host(t->tex), *const x = h ? h : &k_none;
    if (told++ >= 4) {
        return;
    }
    O2N_ERR("NVN: no depth target is bound: the one asked for is texture %u (%ux%u%s) of NVN "
            "format 0x%x, which has no depth or stencil, and the GPU would stop the channel",
            t->tex, x->width, x->height, x->fini ? ", finalized" : "", x->format);
}

static void note_uncached_target(const RecTarget *t, uint32_t i)
{
    const NvnTexHost *const h = nvn_tex_host(t->tex);
    if (h) {
        note_uncached(h->pool, 1ull << 63 | (uint64_t)h->width << 24 | h->height << 8 | h->format,
                      "colour target %u (%ux%u, NVN format 0x%x)", i, h->width, h->height,
                      h->format);
    }
}

/* Makes the views of a record's targets. deko3d reads every entry it is
   given, so the list stops at the first colour target without an image and
   the ones behind it are not bound.
     The depth target must have a depth or stencil format. Records name
   textures by slot: targets kept to be bound again (after a texture clear)
   can name a slot that went from a finalized depth texture to another
   texture, and a colour format as the depth target fails the GPU channel
   (method 0x3fa DepthTargetFormat) with everything after it in the list
   lost. targets_restore leaves such slots out by their generation
   (rt.last_gen); this test is the second line. */
static void rt_views(const RecRenderTargets *r, TargetViews *v)
{
    const uint32_t want = r->ncolor < 8 ? r->ncolor : 8;
    uint32_t n = 0;
    while (n < want && target_view(&r->color[n], &v->colour[n])) {
        v->list[n] = &v->colour[n];
        if (g_o2n_gfx.diagnostics) {
            note_uncached_target(&r->color[n], n);
        }
        n++;
    }
    v->n = n;
    if (n < want && r->color[n].tex) {
        colour_missing_log(&r->color[n], n);
    }
    v->has_depth = target_view(&r->depth, &v->depth);
    if (v->has_depth && !target_is_depth(&r->depth)) {
        not_depth_log(&r->depth);
        v->has_depth = false;
    }
}

/* v: the 32-bit word at gpu, if block mb of size bytes from base on has it. */
static bool word_in_block(DkVariable *v, uint64_t gpu, DkMemBlock mb, uint64_t base, uint64_t size)
{
    if (!mb || gpu < base || gpu - base + sizeof(uint32_t) > size) {
        return false;
    }
    dkVariableInitialize(v, mb, (uint32_t)(gpu - base));
    return true;
}

/* An event's 32-bit word at gpu as a deko3d variable: its block is a whole
   pool's or one of a pool's windows. Service thread only (the window lists). */
static bool event_word(uint64_t gpu, DkVariable *v)
{
    const NvnPoolHost *const end = g_nvn.pools + nvn_pools_top();
    bool found = false;
    for (const NvnPoolHost *p = g_nvn.pools; p < end && !found; p++) {
        if (!p->used) {
            continue;
        }
        found = __atomic_load_n(&p->state, __ATOMIC_ACQUIRE) == 1 &&
                word_in_block(v, gpu, p->mb, p->gpu, p->size);
        for (const NvnRange *w = p->part.list; w && !found; w = w->next) {
            found = word_in_block(v, gpu, w->mb, w->gpu, w->hi - w->lo);
        }
    }
    return found;
}

static bool is_3d(const NvnTexHost *h)
{
    return h && h->target == NVN_TARGET_3D;
}

/* target_view gives a 3D texture's whole volume; this is the first slice the
   game's view asked for, which copies add to z and rt_bind binds. */
static uint32_t view_slice(const RecTarget *t)
{
    if (!(t->view.set & NVN_VIEW_LAYERS) || !t->tex || !is_3d(nvn_tex_host(t->tex))) {
        return 0;
    }
    return t->view.min_layer;
}

void o2nCmdBufSetColorTargetLayer(DkCmdBuf obj, uint32_t id, uint32_t first, uint32_t count);

/* Binds targets; r is their record, NULL for the runtime's own. deko3d binds
   a 3D colour target at slice 0 and leaves the hardware's base layer register
   alone, so the slices of r's 3D targets are written behind it
   (o2n_dk_extra.cpp). The register keeps its value over a bind: targets
   that had a slice before and have none now get 0. */
static void rt_bind(DkCmdBuf cb, NvnReplayState *rs, const RecRenderTargets *r,
                    const DkImageView *const *color, uint32_t n, const DkImageView *depth)
{
    dkCmdBufBindRenderTargets(cb, color, n, depth);
    uint32_t sliced = 0;
    if (r) {
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t first = view_slice(&r->color[i]);
            if (first) {
                const uint32_t count = r->color[i].view.nlayers;
                o2nCmdBufSetColorTargetLayer(cb, i, first, count ? count : 1);
                sliced |= 1u << i;
            }
        }
    }
    for (uint32_t left = rs->rt.layered & ~sliced; left; left &= left - 1) {
        o2nCmdBufSetColorTargetLayer(cb, (uint32_t)__builtin_ctz(left), 0, 0);
    }
    rs->rt.layered = (uint8_t)sliced;
}
void o2nCmdBufSetRenderCondition(DkCmdBuf obj, DkGpuAddr addr, uint32_t mode);

/* gpu_render_condition (o2n/config.h). Off: the game's render conditions do
   not reach the GPU and everything is drawn. */
static uint32_t g_render_cond_mode;
static bool g_render_cond = true;
static uint64_t g_rc_sets; /* conditions set since the last frame pacing summary */

void o2n_nvn_set_render_cond(uint32_t mode)
{
    g_render_cond = mode != O2N_RENDER_COND_OFF;
    g_render_cond_mode = mode;
}

/* One slice of a rectangle in blocks of bw x bh texels, in texels. */
static DkImageRect slice_texels(const DkImageRect *r, uint32_t bw, uint32_t bh, uint32_t z)
{
    return (DkImageRect){r->x * bw, r->y * bh, z, r->width * bw, r->height * bh, 1};
}

/* A side of a copy: the rectangle r of view v of a texture, in blocks of
   bw x bh texels (1 x 1 uncompressed). */
typedef struct {
    const RecTarget *t; /* the texture; copy_slices does not need it */
    const DkImageView *v;
    DkImageRect r;
    uint32_t bw, bh;
} CopySide;

/* Copies src's slices one by one through the queue's staging block: image to
   buffer, buffer to image. For 3D textures, where dkCmdBufCopyImage of deko3d
   0.5.0 takes the source from the view's first slice whatever srcRect->z says
   (dk_image.cpp: srcZ = z); its buffer copies do add z, and want texels. bpb
   is a source block's bytes. flip_z takes the source's last slice first, as
   dkCmdBufCopyImage does. False: no staging memory. */
static bool copy_slices(NvnQueueHost *q, const CopySide *src, const CopySide *dst, uint32_t bpb,
                        bool flip_z)
{
    QueueBlock *const stage = &g_rings[queue_index(q)].stg;
    const uint64_t bytes = (uint64_t)src->r.width * src->r.height * bpb;
    if (!bytes || !queue_block(stage, bytes, "a copy from slices of a 3D texture")) {
        return false;
    }
    const DkCopyBuf buf = {.addr = dkMemBlockGetGpuAddr(stage->mem)}; /* strides 0: packed */
    const uint32_t n = src->r.depth ? src->r.depth : 1;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t z = src->r.z + (flip_z ? n - 1 - i : i);
        const DkImageRect from = slice_texels(&src->r, src->bw, src->bh, z);
        const DkImageRect to = slice_texels(&dst->r, dst->bw, dst->bh, dst->r.z + i);
        /* First nobody may still read the block, then the slice is in it. */
        dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
        dkCmdBufCopyImageToBuffer(q->cb, src->v, &from, &buf, 0);
        dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
        dkCmdBufCopyBufferToImage(q->cb, &buf, dst->v, &to, 0);
    }
    return true;
}

/* The DkImageFormat t's copy view v works with, 0 if unknown. */
static uint32_t view_dk_format(const RecTarget *t, const DkImageView *v)
{
    if (v->format) {
        return (uint32_t)v->format;
    }
    const O2nNvnFormat *f = o2n_nvn_format(copy_format(t));
    return f ? f->image : 0;
}

/* Bytes of one of its blocks. */
static uint32_t view_block_bytes(const RecTarget *t, const DkImageView *v)
{
    uint32_t bw, bh;
    return o2n_dk_format_block(view_dk_format(t, v), &bw, &bh);
}

static bool layered_target(uint32_t target)
{
    switch (target) {
    case NVN_TARGET_1D_ARRAY:
    case NVN_TARGET_2D_ARRAY:
    case NVN_TARGET_CUBEMAP:
    case NVN_TARGET_CUBEMAP_ARRAY:
    case NVN_TARGET_2D_MULTISAMPLE_ARRAY:
        return true;
    default:
        return false;
    }
}

/* dkCmdBufCopyImage that heeds the source's z, which deko3d ignores (see
   copy_slices). A layered source: its view is moved to that layer, whole
   layers being what deko3d does move by. With a 3D texture on a side (and,
   for a 3D source alone, a slice past the first): copy_slices, as an image to
   image copy does not write a 3D destination's later slices either.
   FlipZ is the one flag dkCmdBufCopyImage has. */
static void copy_image(NvnQueueHost *q, const CopySide *src, const CopySide *dst, uint32_t flags)
{
    const uint32_t flip_z = flags & DkBlitFlag_FlipZ;
    DkImageRect sr = src->r;
    const bool into_3d = is_3d(nvn_tex_host(dst->t->tex));
    const NvnTexHost *h = sr.z || into_3d ? nvn_tex_host(src->t->tex) : NULL;
    if (h && (into_3d || is_3d(h))) {
        ONCE_INFO("NVN: slices of 3D textures are copied one by one through a buffer (first copy: "
                  "%ux%ux%u, slice %u to slice %u)",
                  sr.width, sr.height, sr.depth, sr.z, dst->r.z);
        if (!copy_slices(q, src, dst, view_block_bytes(src->t, src->v), flip_z != 0)) {
            ONCE("NVN: skipped for lack of staging memory: a copy with slices of a 3D texture "
                 "(format 0x%x, from slice %u)",
                 h->format, sr.z);
        }
        return;
    }
    DkImageView sv = *src->v;
    if (h && layered_target(h->target)) {
        const uint32_t count = sr.depth ? sr.depth : 1;
        const uint32_t first = (uint32_t)sv.layerOffset + sr.z;
        if (h->layers && first + count > h->layers) {
            ONCE("NVN: a copy names layers %u to %u, but the texture has only %u; it is not made",
                 first,
                 first + count - 1, h->layers);
            return;
        }
        sv.layerOffset = (uint16_t)first;
        sv.layerCount = (uint16_t)count;
        sr.z = 0;
    }
    dkCmdBufCopyImage(q->cb, &sv, &sr, dst->v, &dst->r, flip_z);
}

/* A w x h 2D image in a queue block, for the slices of 3D textures. *align
   gets the layout's alignment when that is what a block cannot give, else 0.
   Any earlier use of the block is the caller's to wait for. */
static bool slice_image(QueueBlock *b, uint32_t format, uint32_t flags, uint32_t w, uint32_t h,
                        const char *what, DkImage *img, DkImageView *view, uint32_t *align)
{
    DkImageLayoutMaker maker;
    dkImageLayoutMakerDefaults(&maker, g_nvn.dev);
    maker.format = (DkImageFormat)format;
    maker.flags = flags;
    maker.dimensions[0] = w;
    maker.dimensions[1] = h;
    DkImageLayout layout;
    dkImageLayoutInitialize(&layout, &maker);
    *align = dkImageLayoutGetAlignment(&layout);
    if (*align > DK_MEMBLOCK_ALIGNMENT) {
        return false;
    }
    *align = 0;
    if (!queue_block(b, dkImageLayoutGetSize(&layout), what)) {
        return false;
    }
    dkImageInitialize(img, &layout, b->mem, 0);
    dkImageViewDefaults(view, img);
    return true;
}

/* slice_image for blits, of the format t's view has. */
static bool blit_slice_image(QueueBlock *b, const RecTarget *t, const DkImageView *v,
                             const DkImageRect *r, DkImage *img, DkImageView *view)
{
    const uint32_t format = view_dk_format(t, v);
    uint32_t align;
    return format && slice_image(b, format, DkImageFlags_Usage2DEngine, r->width, r->height,
                                 "a blit with slices of a 3D texture", img, view, &align);
}

/* dkCmdBufBlitImage, or for 3D textures a blit for every slice through 2D
   images of the queue's. deko3d steps from slice to slice of a 3D image by
   its layer size, the size of the whole volume (fromImageView: m_layerStride
   = m_layerSize), and so leaves the texture at the second slice or with a
   first one past 0; and nvn.c gives 3D images no 2D engine use at all. A 3D
   source's slice is copied into the one image before the blit, a 3D
   destination's comes out of the other after it (copy_slices). */
static void blit_image(NvnQueueHost *q, const CopySide *src, const CopySide *dst, uint32_t flags)
{
    const DkCmdBuf cb = q->cb;
    const DkImageRect *const sr = &src->r, *const dr = &dst->r;
    const bool from_3d = is_3d(nvn_tex_host(src->t->tex));
    const bool into_3d = is_3d(nvn_tex_host(dst->t->tex));
    if (!from_3d && !into_3d) {
        dkCmdBufBlitImage(cb, src->v, sr, dst->v, dr, flags, 0);
        return;
    }
    ONCE_INFO("NVN: slices of 3D textures are blitted one by one through 2D images (first blit: "
              "%ux%ux%u at slice %u to %ux%ux%u at slice %u)",
              sr->width, sr->height, sr->depth, sr->z, dr->width, dr->height, dr->depth, dr->z);
    QueueRing *ring = &g_rings[queue_index(q)];
    DkImage simg, dimg;
    DkImageView sflat, dflat;
    if ((from_3d && !blit_slice_image(&ring->bsrc, src->t, src->v, sr, &simg, &sflat)) ||
        (into_3d && !blit_slice_image(&ring->bdst, dst->t, dst->v, dr, &dimg, &dflat))) {
        ONCE("NVN: slices of a 3D texture are not blitted: the 2D images to do it with got no "
             "memory");
        return;
    }
    const uint32_t sbytes = view_block_bytes(src->t, src->v);
    const uint32_t dbytes = view_block_bytes(dst->t, dst->v);
    const CopySide s2d = {.v = &sflat, .r = {0, 0, 0, sr->width, sr->height, 1}, .bw = 1, .bh = 1};
    const CopySide d2d = {.v = &dflat, .r = {0, 0, 0, dr->width, dr->height, 1}, .bw = 1, .bh = 1};
    const uint32_t n = dr->depth ? dr->depth : 1;
    for (uint32_t i = 0; i < n; i++) {
        /* This slice of each side, in the texture itself. */
        const uint32_t z = sr->z + ((flags & DkBlitFlag_FlipZ) ? n - 1 - i : i);
        const CopySide s1 = {.v = src->v, .r = slice_texels(sr, 1, 1, z), .bw = 1, .bh = 1};
        const CopySide d1 = {
            .v = dst->v, .r = slice_texels(dr, 1, 1, dr->z + i), .bw = 1, .bh = 1};
        dkCmdBufBarrier(cb, DkBarrier_Full, 0);
        if (from_3d) {
            if (!copy_slices(q, &s1, &s2d, sbytes, false)) {
                return;
            }
            dkCmdBufBarrier(cb, DkBarrier_Full, 0);
        }
        const CopySide *const from = from_3d ? &s2d : &s1, *const to = into_3d ? &d2d : &d1;
        dkCmdBufBlitImage(cb, from->v, &from->r, to->v, &to->r,
                          flags & ~(uint32_t)DkBlitFlag_FlipZ, 0);
        if (into_3d) {
            dkCmdBufBarrier(cb, DkBarrier_Full, 0);
            if (!copy_slices(q, &d2d, &d1, dbytes, false)) {
                return;
            }
        }
    }
    dkCmdBufBarrier(cb, DkBarrier_Full, DkInvalidateFlags_Image);
}

/* The first few texture clears are logged as the replay gets to them. */
static uint32_t g_ct_told;
#define CT_TOLD 8

/* A texture clear once it is known to be possible. */
typedef struct {
    const NvnTexHost *tex;
    uint32_t format; /* deko3d's, of the view's format */
    RecTarget to;    /* the record's texture, with the layers the region names */
    DkImageView view;
    DkImageRect box; /* z and depth, the slices: only for a 3D texture */
} ClearPlan;

/* Clears box of the image behind v, which becomes the only target. The game's
   targets and scissor 0 are the caller's to put back. */
static void clear_view(NvnQueueHost *q, const DkImageView *v, const DkImageRect *box,
                       uint32_t mask, const uint32_t rgba[4])
{
    const DkScissor inside = {box->x, box->y, box->width, box->height};
    rt_bind(q->cb, &q->rs, NULL, &v, 1, NULL);
    dkCmdBufSetScissors(q->cb, 0, &inside, 1);
    dkCmdBufClearColor(q->cb, 0, mask & DkColorMask_RGBA, rgba);
}

/* The queue's 2D image for slice clears, as large as want says. If that is
   what clr_fill has, the block is large enough and stays. False (logged):
   there is none. */
static bool clear_image(QueueRing *r, const ClearFill *want, DkImage *img, DkImageView *flat)
{
    uint32_t align = 0;
    const bool made = slice_image(&r->clr, want->format, DkImageFlags_UsageRender, want->width,
                                  want->height, "ClearTexture of 3D slices", img, flat, &align);
    if (align) {
        ONCE("NVN: slices of a 3D texture are not cleared: format %u needs an image that begins at "
             "a multiple of %u bytes",
             want->format, align);
    }
    return made;
}

/* Does the game clear slices when it loads a scene, or every frame? A line at
   64 slices and whenever the count passes the next power of two. */
static void clear_slices_count(uint32_t n)
{
    static uint32_t cleared;
    const uint32_t before = cleared;
    cleared += n;
    if (cleared >= 64 && (cleared ^ before) > (cleared & before)) {
        O2N_INFO("NVN: 3D textures: %u slices were cleared in %lu presents", cleared,
                 LU(g_presents_seen));
    }
}

/* Clears the plan's slices of a 3D texture. deko3d has no render target of one
   slice here, and an image to image copy does not write the later slices of a
   3D texture: a 2D image of the queue's is cleared instead and goes into every
   slice by copy_slices, as texel uploads do. With only some channels to clear,
   each slice comes into the image first, for the channels that stay. */
static void clear_slices(NvnQueueHost *q, const ClearPlan *p, uint32_t mask,
                         const uint32_t rgba[4])
{
    QueueRing *const r = &g_rings[queue_index(q)];
    const DkImageRect *const box = &p->box;
    const ClearFill want = {
        p->format, box->width, box->height, {rgba[0], rgba[1], rgba[2], rgba[3]}};
    DkImage img;
    DkImageView flat;
    if (!clear_image(r, &want, &img, &flat)) {
        return;
    }
    clear_slices_count(box->depth);
    const bool masked = (mask & DkColorMask_RGBA) != DkColorMask_RGBA;
    /* Volumes are often cleared slice by slice: the colour may still be there. */
    bool filled = !masked && r->clr_filled && !memcmp(&r->clr_fill, &want, sizeof(want));
    if (g_ct_told < CT_TOLD) {
        O2N_INFO("NVN:   texture clear %u: slices %u+%u, %ux%u at %u,%u, by a 2D image at gpu "
                 "0x%lx%s%s",
                 g_ct_told, box->z, box->depth, box->width, box->height, box->x, box->y,
                 LU(dkMemBlockGetGpuAddr(r->clr.mem)),
                 masked ? ", with each slice read first (channels masked)" : "",
                 filled ? ", which still has this colour" : "");
    }
    uint32_t bw, bh;
    const uint32_t bytes = o2n_dk_format_block(p->format, &bw, &bh);
    const CopySide image = {.v = &flat, .r = {0, 0, 0, want.width, want.height, 1}, .bw = 1, .bh = 1};
    CopySide slice = {.v = &p->view, .r = slice_texels(box, 1, 1, box->z), .bw = 1, .bh = 1};
    r->clr_filled = false;
    bool ok = true;
    for (const uint32_t end = box->z + box->depth; ok && slice.r.z < end; slice.r.z++) {
        if (!filled) {
            /* Earlier copies out of the image end before it changes. */
            dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
            if (masked) {
                ok = copy_slices(q, &slice, &image, bytes, false);
                if (!ok) {
                    break;
                }
                dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
            }
            clear_view(q, &flat, &image.r, mask, rgba);
            /* The copy engine reads what was rendered. */
            dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
            filled = !masked; /* the next slice then needs its copy alone */
        }
        ok = copy_slices(q, &image, &slice, bytes, false);
    }
    if (!ok) {
        O2N_ERR("NVN: a ClearTexture of 3D slices is skipped for lack of staging memory");
        return;
    }
    r->clr_fill = want;
    r->clr_filled = filled;
    /* Samplers must not see texture cache lines from before. */
    dkCmdBufBarrier(q->cb, DkBarrier_Full, DkInvalidateFlags_Image);
}

/* How many of the n places from `from` on lie below size. */
static uint32_t span_inside(uint32_t from, uint32_t n, uint32_t size)
{
    const uint32_t left = from < size ? size - from : 0;
    return n < left ? n : left;
}

/* The part of the clear's region that lies in the level the view names of 3D
   texture p->tex. False (logged): there is none, or the format is
   block-compressed. */
static bool clear_box(const RecClearTex *r, ClearPlan *p)
{
    const NvnTexHost *const x = p->tex;
    const NvnView *const v = &r->dst.view;
    const NvnCopyRegion *const at = &r->r;
    uint32_t bw = 1, bh = 1;
    o2n_dk_format_block(p->format, &bw, &bh);
    if (bw != 1 || bh != 1) {
        ONCE("NVN: a 3D texture of format 0x%x is block-compressed, and ClearTexture cannot do "
             "those; nothing is cleared",
             x->format);
        return false;
    }
    /* The game counts levels from its first; the image starts at level cut. */
    const uint32_t asked = (v->set & NVN_VIEW_LEVELS) ? v->base_level : 0;
    const uint32_t cut = asked > x->cut ? asked - x->cut : 0, level = cut < 31 ? cut : 31;
    const uint32_t w = level_side(x->width, level), h = level_side(x->height, level);
    const uint32_t slices = level_side(x->layers, level);
    const uint32_t base = (v->set & NVN_VIEW_LAYERS) ? v->min_layer : 0;
    /* Layers have 16 bits in a view, so slices do too. */
    const uint16_t first = (uint16_t)(base + (uint32_t)at->z);
    const uint16_t depth = at->depth > 0 ? (uint16_t)at->depth : 0;
    p->box = (DkImageRect){.x = (uint32_t)at->x,
                           .y = (uint32_t)at->y,
                           .z = first,
                           .width = span_inside((uint32_t)at->x, (uint32_t)at->width, w),
                           .height = span_inside((uint32_t)at->y, (uint32_t)at->height, h),
                           .depth = span_inside(first, depth ? depth : 1, slices)};
    if (!p->box.width || !p->box.height || !p->box.depth) {
        ONCE("NVN: ClearTexture names slice %u at %d,%d, which the 3D texture (%ux%ux%u at that "
             "level) does not have; nothing is cleared",
             first, at->x, at->y, w, h, slices);
        return false;
    }
    ONCE_INFO("NVN: slices of a 3D texture are cleared for the first time: texture %u (%ux%ux%u, "
              "format 0x%x), slices %u to %u; each gets a copy of a 2D image that was cleared",
              r->dst.tex, x->width, x->height, x->layers, x->format, first,
              first + p->box.depth - 1);
    return true;
}

/* A target of the game's that is bound again: false if its slot has another
   texture since it was bound. The game finalized the one it meant, and has to
   bind others before it can draw again. */
static bool target_still(const RecTarget *t, uint32_t gen, const char *kind)
{
    const NvnTexHost *h = nvn_tex_host(t->tex);
    if (h && h->gen == gen) {
        return true;
    }
    static bool told;
    if (!told) {
        told = true;
        O2N_INFO("NVN: after a texture clear the game's render targets are bound again, except the "
                 "%s target: slot %u went to a new texture since (the bound one was finalized)",
                 kind, t->tex);
    }
    return false;
}

/* The game's targets and scissor 0 again, after a clear of the runtime's. */
static void targets_restore(NvnQueueHost *q)
{
    NvnReplayState *rs = &q->rs;
    if (rs->rt.set) {
        RecRenderTargets r = rs->rt.last;
        if (r.depth.tex && !target_still(&r.depth, rs->rt.last_gen[0], "depth")) {
            r.depth.tex = 0;
        }
        for (uint32_t i = 0; i < 8 && i < r.ncolor; i++) {
            if (r.color[i].tex && !target_still(&r.color[i], rs->rt.last_gen[i + 1], "colour")) {
                r.color[i].tex = 0;
            }
        }
        TargetViews v;
        rt_views(&r, &v);
        rt_bind(q->cb, rs, &r, v.list, v.n, v.has_depth ? &v.depth : NULL);
    }
    /* Before the game's first: deko3d's, 0 to 0xFFFF (its queue setup makes
       clears follow the scissor as well). */
    static const DkScissor whole = {0, 0, 0xFFFF, 0xFFFF};
    dkCmdBufSetScissors(q->cb, 0, rs->view.scissor0_set ? &rs->view.scissor0 : &whole, 1);
}

static void clear_texture_note(const NvnQueueHost *q, const RecClearTex *r)
{
    if (g_ct_told >= CT_TOLD) {
        return;
    }
    const NvnTexHost *const x = nvn_tex_host(r->dst.tex);
    const NvnView *const v = &r->dst.view;
    const NvnCopyRegion *const at = &r->r;
    g_ct_told++;
    O2N_INFO("NVN: texture clear %u: queue %u, texture %u (target %u), mask 0x%x, region %d,%d,%d "
             "%dx%dx%d, view 0x%x layers %u+%u",
             g_ct_told, queue_index(q) + 1, r->dst.tex, x ? x->target : 0, r->mask, at->x, at->y,
             at->z, at->width, at->height, at->depth, v->set, v->min_layer, v->nlayers);
}

/* Works out what clear r has to do, without a command. False (logged): it
   cannot be done, or there is nothing to clear. */
static bool clear_plan(const RecClearTex *r, ClearPlan *p)
{
    const NvnCopyRegion *const at = &r->r;
    const NvnTexHost *const x = nvn_tex_host(r->dst.tex);
    if (!x || !x->ok || x->buffer) {
        ONCE("NVN: skipped: a ClearTexture on a texture without an image, or on a texture buffer");
        return false;
    }
    *p = (ClearPlan){.tex = x, .to = r->dst};
    NvnView *const v = &p->to.view;
    const O2nNvnFormat *const f =
        o2n_nvn_format((v->set & NVN_VIEW_FORMAT) ? v->format : x->format);
    if (!f || (f->flags & O2N_FMT_DEPTH)) {
        ONCE("NVN: skipped: a ClearTexture on the format 0x%x, which is not a colour format",
             x->format);
        return false;
    }
    p->format = f->image;
    if (at->x < 0 || at->y < 0 || at->z < 0 || at->width <= 0 || at->height <= 0) {
        if (g_ct_told < CT_TOLD) {
            O2N_INFO("NVN:   texture clear %u is skipped: its region is empty or negative",
                     g_ct_told);
        }
        return false;
    }
    /* The region counts its layers from the view's first. */
    if (is_3d(x) || layered_target(x->target)) {
        const uint32_t base = (v->set & NVN_VIEW_LAYERS) ? v->min_layer : 0;
        v->min_layer = (uint16_t)(base + (uint32_t)at->z);
        v->nlayers = (uint16_t)(at->depth > 0 ? at->depth : 1);
        v->set |= NVN_VIEW_LAYERS;
    }
    if (!target_view(&p->to, &p->view)) {
        ONCE("NVN: skipped: a ClearTexture through a view the texture cannot have");
        return false;
    }
    if (is_3d(x)) {
        return clear_box(r, p);
    }
    p->box = (DkImageRect){(uint32_t)at->x, (uint32_t)at->y, 0, (uint32_t)at->width,
                           (uint32_t)at->height, 1};
    return true;
}

/* nvnCommandBufferClearTexture: the region's layers of the texture are bound
   as the only target and cleared inside a scissor; 3D textures by slice. */
static void clear_texture(NvnQueueHost *q, const RecClearTex *r)
{
    clear_texture_note(q, r);
    ClearPlan p;
    if (!clear_plan(r, &p)) {
        return;
    }
    wlog_tex(q, W_CLEAR, p.to.tex, &p.to.view, &r->r);
    color_seen_note(q, p.to.tex, &p.to.view);
    fp_note(q, false);
    if (is_3d(p.tex)) {
        clear_slices(q, &p, r->mask, r->rgba);
    } else {
        clear_view(q, &p.view, &p.box, r->mask, r->rgba);
    }
    targets_restore(q);
}

/* nvnCommandBufferClearBuffer. The value goes inline into the list for the
   first 4 KiB; the rest is copies of what is there already, twice as much
   each time, each after a barrier for the one before. */
static void clear_buffer(NvnQueueHost *q, const RecClearBuf *r)
{
    const uint64_t dst = r->dst, size = r->size;
    if (!dst || !size || ((dst | size) & 3) || size > UINT32_MAX) {
        ONCE("NVN: ClearBuffer left out: 0x%lx bytes at 0x%lx, too many of them or not a multiple "
             "of 4",
             (unsigned long)size, (unsigned long)dst);
        return;
    }
    fp_note(q, true);
    wlog_buf(q, W_BUF, dst, size);
    static uint32_t fill[1024];
    uint64_t done = size < sizeof(fill) ? size : sizeof(fill);
    for (uint32_t i = 0; i < done / 4; i++) {
        fill[i] = r->value;
    }
    dkCmdBufPushData(q->cb, dst, fill, (uint32_t)done);
    for (uint64_t n; done < size; done += n) {
        n = done < size - done ? done : size - done;
        dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
        dkCmdBufCopyBuffer(q->cb, dst, dst + done, (uint32_t)n);
    }
}

/* An indirect draw with its arguments at args. False: draw_ready left it out. */
static bool draw_indirect_at(NvnQueueHost *q, bool indexed, const RecDrawIndirect *r)
{
    if (!draw_ready(q)) {
        return false;
    }
    const DkPrimitive prim = (DkPrimitive)r->prim;
    mk_indirect(q, r->indirect);
    if (!indexed) {
        dkCmdBufDrawIndirect(q->cb, prim, r->indirect);
        return true;
    }
    dkCmdBufBindIdxBuffer(q->cb, (DkIdxFormat)r->type, r->ib);
    dkCmdBufDrawIndexedIndirect(q->cb, prim, r->indirect);
    return true;
}

/* nvnCommandBufferMultiDraw*IndirectCount. The number of draws is in GPU
   memory and deko3d wants it from the CPU, so everything recorded so far is
   sent and waited for, and the count read. */
static void multi_draw_count(NvnQueueHost *q, const RecMultiDraw *r)
{
    ONCE("NVN: MultiDraw*IndirectCount makes its queue wait for the GPU each time, as the CPU has "
         "to read the number of draws");
    ring_submit(q); /* with all that was recorded before */
    dkQueueWaitIdle(q->q);
    ring_begin(q);
    uint32_t count;
    const void *const at = cap_cpu(r->count, sizeof(count));
    if (!at) {
        ONCE("NVN: MultiDraw*IndirectCount draws nothing: the CPU cannot see the buffer with the "
             "count");
        return;
    }
    armDCacheFlush((void *)(uintptr_t)at, sizeof(count)); /* the pool may be CPU-cached */
    memcpy(&count, at, sizeof(count));
    const bool indexed = r->type != UINT32_MAX;
    const uint32_t packed = (indexed ? 5 : 4) * sizeof(uint32_t); /* a draw's arguments */
    const uint32_t step = r->stride ? r->stride : packed;
    RecDrawIndirect one = {r->prim, r->type, r->ib, r->indirect};
    for (uint32_t left = count < r->max ? count : r->max;
         left && draw_indirect_at(q, indexed, &one); left--) {
        one.indirect += step;
    }
}

/* The last event each queue waited for [0] and signalled [1]: the watchdog's
   report names the word a stuck queue may be waiting on. */
typedef struct {
    uint64_t gpu; /* the event's word */
    uint64_t rec; /* the record's number */
    uint32_t value;
    uint32_t mode;
} EvSeen;
static EvSeen g_ev_seen[NVN_MAX_QUEUES][2];

/* NVN events are GPU semaphores on the event's word. */
static void event_op(NvnQueueHost *q, const RecEvent *r)
{
    DkVariable word;
    if (!event_word(r->gpu, &word)) {
        ONCE("NVN: no GPU block holds the event at 0x%lx: nothing signals it and nothing waits for "
             "it",
             LU(r->gpu));
        return;
    }
    g_ev_seen[queue_index(q)][!r->wait] = (EvSeen){r->gpu, q->records, r->value, r->mode};
    if (r->wait) {
        /* NVNeventWaitMode: 0 equal, 1 greater or equal with wrap. */
        q->ev_wait |= 1;
        dkCmdBufWaitVariable(q->cb, &word,
                             r->mode ? DkVarCompareOp_Sequential : DkVarCompareOp_Equal, r->value);
        return;
    }
    /* By NVNeventSignalLocation: top, vertex pipe, bottom. */
    static const uint8_t k_place[] = {DkPipelinePos_Top, DkPipelinePos_Rasterizer,
                                      DkPipelinePos_Bottom};
    if (r->loc) {
        compute_wait(q); /* open compute work ends first */
    }
    /* NVNeventSignalMode: 0 write, 1 add. */
    dkCmdBufSignalVariable(q->cb, &word, r->mode ? DkVarOp_Add : DkVarOp_Set, r->value,
                           (DkPipelinePos)k_place[r->loc < 2 ? r->loc : 2]);
}

/* How many floats follow the kind of a state record (ST_*); 0: its words are
   whole numbers. */
static const uint8_t k_state_floats[] = {
    [ST_ALPHA_REF] = 1,  [ST_BLEND_COLOR] = 4, [ST_LINE_WIDTH] = 1,      [ST_POINT_SIZE] = 1,
    [ST_DILATE] = 1,     [ST_TESS_OUTER] = 4,  [ST_TESS_INNER] = 2,      [ST_COVERAGE_TABLE] = 16};

/* A state of n floats; those the record does not have are 0. */
static void state_floats(DkCmdBuf cb, const RecWords *r, uint32_t n)
{
    float f[16] = {0};
    const uint32_t have = r->n - 1;
    memcpy(f, &r->words[1], (n < have ? n : have) * sizeof(f[0]));
    switch (r->words[0]) {
    case ST_LINE_WIDTH:     dkCmdBufSetLineWidth(cb, f[0]); break;
    case ST_POINT_SIZE:     dkCmdBufSetPointSize(cb, f[0]); break;
    case ST_ALPHA_REF:      dkCmdBufSetAlphaRef(cb, f[0]); break;
    case ST_DILATE:         dkCmdBufSetConservativeRasterDilate(cb, f[0]); break;
    case ST_BLEND_COLOR:    dkCmdBufSetBlendConst(cb, f[0], f[1], f[2], f[3]); break;
    case ST_TESS_INNER:     dkCmdBufSetTessInnerLevels(cb, f[0], f[1]); break;
    case ST_TESS_OUTER:     dkCmdBufSetTessOuterLevels(cb, f[0], f[1], f[2], f[3]); break;
    case ST_COVERAGE_TABLE: dkCmdBufSetCoverageModulationTable(cb, f); break;
    }
}

/* Draws no longer depend on a render condition's memory. */
static void cond_end(NvnQueueHost *q)
{
    if (q->rs.cond.mode) {
        q->rs.cond.mode = 0;
        o2nCmdBufSetRenderCondition(q->cb, 0, 1);
    }
}

/* A render condition. With the setting off it is not used, and one from
   before the setting changed ends. */
static void state_cond(NvnQueueHost *q, const RecWords *r)
{
    NvnReplayState *const rs = &q->rs;
    g_rc_sets++;
    if (g_render_cond && r->n < 4) {
        return;
    }
    rs->render_off = 0;
    if (!g_render_cond) {
        cond_end(q);
        return;
    }
    const uint32_t mode = r->words[1], low = r->words[2], high = r->words[3];
    rs->cond.addr = (uint64_t)high << 32 | low;
    rs->cond.mode = mode & 1 ? 4 : 3; /* the hardware's: draw if not equal, if equal */
    o2nCmdBufSetRenderCondition(q->cb, rs->cond.addr, rs->cond.mode);
}

/* words: the first viewport, how many, then one word each with the source of
   x, y, z and w in its bytes. A record that does not fit does nothing. */
static void state_swizzles(NvnQueueHost *q, const RecWords *r)
{
    enum { VIEWPORTS = sizeof(q->rs.view.swizzle) / sizeof(q->rs.view.swizzle[0]) };
    if (r->n < 3) {
        return;
    }
    const uint32_t first = r->words[1], n = r->words[2];
    if (first >= VIEWPORTS || n > VIEWPORTS - first || n > r->n - 3) {
        return;
    }
    DkViewportSwizzle to[VIEWPORTS];
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t of = r->words[3 + i] & 0x07070707u;
#define AXIS(k) ((DkSwizzle)(of >> 8 * (k) & 7))
        to[i] = (DkViewportSwizzle){AXIS(0), AXIS(1), AXIS(2), AXIS(3)};
#undef AXIS
        q->rs.view.swizzle[first + i] = of;
    }
    dkCmdBufSetViewportSwizzles(q->cb, first, to, n);
}

/* Two offsets of five bits in one register. deko3d checks that in its debug
   build only: a larger x would run into y. */
static void state_subpixel(DkCmdBuf cb, uint32_t x, uint32_t y)
{
    enum { MOST = 31 };
    if (x > MOST || y > MOST) {
        ONCE("NVN: SetSubpixelPrecisionBias(%u, %u) asks for more than 31 bits and gets 31", x, y);
    }
    dkCmdBufSetSubpixelPrecisionBias(cb, x < MOST ? x : MOST, y < MOST ? y : MOST);
}

/* A state record: words[0] is its kind (ST_*), the values follow. */
static void state_op(NvnQueueHost *q, const RecWords *r)
{
    if (!r->n) {
        return;
    }
    const uint32_t kind = r->words[0];
    const uint32_t floats = kind < sizeof(k_state_floats) ? k_state_floats[kind] : 0;
    if (floats) {
        state_floats(q->cb, r, floats);
        return;
    }
    const uint32_t v = r->n > 1 ? r->words[1] : 0;
    NvnReplayState *const rs = &q->rs;
    switch (kind) {
    /* What the replay itself looks at. */
    case ST_COMPUTE_ENABLE: rs->compute_off = !v; break;
    case ST_COPY_ENABLE:    rs->copy_off = !v; break;
    case ST_RENDER_ENABLE:
        rs->render_off = !v;
        cond_end(q);
        break;
    case ST_RENDER_COND:
        state_cond(q, r);
        break;
    /* What goes out with the polygon state. */
    case ST_DEPTH_CLAMP:
    case ST_PROVOKING:
        if (kind == ST_PROVOKING) {
            rs->rast.provoking = v & 1 ? 2 : 1;
        } else {
            rs->rast.depth_clamp = v != 0;
        }
        rast_bind(q->cb, rs);
        break;
    /* What is a command of its own. */
    case ST_VIEWPORT_SWIZZLE:
        state_swizzles(q, r);
        break;
    case ST_SAMPLE_MASK:
        /* The X1 takes 16 bits. With more (a game's -1) the method
           MultisampleSampleMask is an error, and the channel is gone. */
        dkCmdBufSetSampleMask(q->cb, v & 0xFFFF);
        break;
    case ST_CONSERVATIVE:
        dkCmdBufSetConservativeRasterEnable(q->cb, v != 0);
        break;
    case ST_SUBPIXEL_BIAS:
        state_subpixel(q->cb, v, r->n > 2 ? r->words[2] : 0);
        break;
    case ST_DISCARD_COLOR:
        if (v < DK_MAX_RENDER_TARGETS) {
            dkCmdBufDiscardColor(q->cb, v);
        }
        break;
    case ST_DISCARD_DS:    dkCmdBufDiscardDepthStencil(q->cb); break;
    case ST_RESOLVE_DEPTH: dkCmdBufResolveDepthValues(q->cb); break;
    default:
        ONCE("NVN: a state record of the unknown kind %u is passed over", kind);
        break;
    }
}

/* Frames the present gate does not show (o2n/pgate.h O2nRepeat) can leave
   out work that the next shown frame does again. Without present_gate_keep
   that is whatever each of the last UNSHOWN_EVERY shown frames did: passes
   (the draws, clears and occlusion counts with the same render targets and
   origin of viewport 0), dispatches (told apart by the shader alone, as a
   grid that follows the scene's size would count from 0 at every resize),
   texture clears and resolves. Everything else runs, since no later frame
   need repeat it: a cache may be filled once, in whatever frame first wants
   a glyph, and some work is done every second frame. If a game swaps targets
   by frame parity and the gate falls in step with it, shown frames never
   repeat a pass and the others draw it; the present gate summary's counts
   tell. */
#define UNSHOWN_EVERY 30u
#define UNSHOWN_WARM 300u /* shown frames before keep mode names dropped work */
static O2nRepeat g_rep;      /* what shown frames did: passes, dispatches, clears, resolves */
static O2nRepeat g_rep_rt;   /* present_gate_keep: the targets they drew into (pass.rt_key) */
static uint32_t g_shown_gen; /* the shown frames so far */

/* The parts of the frames not shown, as the present gate summary counts
   them; a pass counts when its targets are bound. UN_DRAW is the draws of
   kept shaders, UN_KINDS a record that always runs. */
enum { UN_PASS, UN_CS, UN_CLEAR, UN_RESOLVE, UN_BUF, UN_DRAW, UN_KINDS };
static uint64_t g_un_ran[UN_KINDS], g_un_dropped[UN_KINDS], g_un_evicted;

/* Lines about what those frames do, at most UNSHOWN_NOTES of each kind and
   each thing once. */
#define UNSHOWN_NOTES 32
#define UNSHOWN_NEW 8u /* frames that new work was in none of (unshown_new) */
typedef struct {
    uint64_t key[UNSHOWN_NOTES];
    uint32_t n;
} UnNotes;
static UnNotes g_un_cs, g_un_clears, g_un_passes, g_un_news;

/* Is key's line due? Then it is taken as written. */
static bool un_note_due(UnNotes *l, uint64_t key)
{
    for (uint32_t i = 0; i < l->n; i++) {
        if (l->key[i] == key) {
            return false;
        }
    }
    if (l->n == UNSHOWN_NOTES) {
        return false;
    }
    l->key[l->n++] = key;
    return true;
}

/* The texture a pass is named by: colour target 0, else the depth target. */
static uint32_t pass_tex(const RecRenderTargets *r)
{
    return r->ncolor && r->color[0].tex ? r->color[0].tex : r->depth.tex;
}

static void unshown_note_cs(uint64_t key)
{
    const bool due = un_note_due(&g_un_cs, key);
    if (!due) {
        return;
    }
    if (g_nvn_gate.nkeep) {
        O2N_INFO("NVN: present gate: compute shader %016lx is not in present_gate_keep, so frames "
                 "not shown leave it out (line %u of at most %u)",
                 (unsigned long)key, g_un_cs.n, UNSHOWN_NOTES);
    } else {
        O2N_INFO("NVN: present gate: compute shader %016lx was not in the last frame shown, so it "
                 "runs in those that are not (line %u of at most %u)",
                 (unsigned long)key, g_un_cs.n, UNSHOWN_NOTES);
    }
}

static void unshown_note_clear(uint32_t slot, bool ran)
{
    if (!un_note_due(&g_un_clears, slot)) {
        return;
    }
    const TexFacts t = tex_facts(slot);
    O2N_INFO("NVN: present gate: frames not shown %s clears of texture %u (%ux%u, NVN format "
             "0x%x), which the last frame shown did not have (line %u of at most %u)",
             ran ? "run" : "leave out", slot, t.w, t.h, t.format, g_un_clears.n, UNSHOWN_NOTES);
}

static void unshown_note_pass(const NvnReplayState *rs, bool ran)
{
    if (!un_note_due(&g_un_passes, rs->pass.key)) {
        return;
    }
    const uint32_t slot = pass_tex(&rs->rt.last);
    const TexFacts t = tex_facts(slot);
    const DkViewport *v = &rs->view.port[0];
    O2N_INFO("NVN: present gate: frames not shown %s the draws into texture %u (%ux%u, NVN format "
             "0x%x, %u colour target(s)) with the viewport %d,%d %dx%d, which the last shown frame "
             "did not have (line %u of at most %u)",
             ran ? "run" : "leave out", slot, t.w, t.h, t.format, rs->rt.last.ncolor, (int)v->x,
             (int)v->y, (int)v->width, (int)v->height, g_un_passes.n, UNSHOWN_NOTES);
}

/* New work that ran (unshown_new). One line for a texture, not for each layer
   or level: a load can draw a great many. */
static void unshown_note_new(uint32_t slot, bool clear, const NvnReplayState *rs)
{
    if (g_shown_gen < UNSHOWN_WARM || !un_note_due(&g_un_news, (uint64_t)slot << 1 | clear)) {
        return;
    }
    const TexFacts t = tex_facts(slot);
    O2N_INFO("NVN: present gate: a frame that is not shown does work which the last %u frames did "
             "not: %s texture %u (%ux%u, NVN format 0x%x)%s, shown frame %u (line %u, %u is the "
             "limit)",
             UNSHOWN_NEW, clear ? "a clear of" : "draws into", slot, t.w, t.h, t.format,
             !clear && rs->rt.last.ncolor > 1 ? " and more colour targets" : "", g_shown_gen,
             g_un_news.n, UNSHOWN_NOTES);
}

/* A target in a key: its texture and where the view starts. */
static uint64_t target_key(const RecTarget *t, uint64_t h)
{
    const uint32_t at[3] = {t->tex, (t->view.set & NVN_VIEW_LEVELS) ? t->view.base_level : 0u,
                            (t->view.set & NVN_VIEW_LAYERS) ? t->view.min_layer : 0u};
    return o2n_repeat_hash(at, sizeof(at), h);
}

/* Viewport 0 or the targets changed: another pass, not decided yet. */
static void pass_key_update(NvnReplayState *rs)
{
    const float origin[2] = {rs->view.port[0].x, rs->view.port[0].y};
    rs->pass.gen = 0;
    rs->pass.key = o2n_repeat_hash(origin, sizeof(origin), rs->pass.rt_key);
}

static void pass_targets(NvnReplayState *rs, const RecRenderTargets *r)
{
    uint64_t key = target_key(&r->depth, r->ncolor);
    for (uint32_t i = 0; i < 8 && i < r->ncolor; i++) {
        key = target_key(&r->color[i], key);
    }
    rs->pass.rt_key = key;
    pass_key_update(rs);
}

/* The key of the compute shader a dispatch would run, 0 without one. */
static uint64_t cs_key(const NvnReplayState *rs)
{
    const NvnProgHost *p = nvn_prog_host(rs->prog.compute);
    if (!p || p->state != 1) {
        return 0;
    }
    uint32_t i = 0;
    while (i < p->n && p->sh[i]->dk_stage != DkStage_Compute) {
        i++;
    }
    return i < p->n ? p->sh[i]->key : 0;
}

/* Which part of a frame (UN_*) a record is. Of the counters only occlusion
   counts go with their pass; timestamps and the others always run. */
static uint32_t un_part(uint32_t op, const void *pl)
{
    switch (op) {
    case OP_CLEAR_COLOR: case OP_CLEAR_DS:
    case OP_DRAW: case OP_DRAW_IDX:
    case OP_DRAW_INDIRECT: case OP_DRAW_IDX_INDIRECT: case OP_MULTI_DRAW_COUNT:
        return UN_PASS;
    case OP_COUNTER: {
        const RecBuffer *c = pl;
        return c->slot == 1 || c->stage == 0 || c->stage == 16 ? UN_KINDS : UN_PASS;
    }
    case OP_DISPATCH:
    case OP_DISPATCH_INDIRECT:
        return UN_CS;
    case OP_CLEAR_TEX:
        return UN_CLEAR;
    case OP_RESOLVE:
        return UN_RESOLVE;
    case OP_CLEAR_BUF:
        return UN_BUF;
    default:
        return UN_KINDS;
    }
}

/* The key in g_rep of a dispatch, texture clear or resolve. */
static uint64_t part_key(const NvnReplayState *rs, uint32_t part, const void *pl)
{
    if (part == UN_CLEAR) {
        return target_key(&((const RecClearTex *)pl)->dst, 0x54);
    }
    if (part == UN_RESOLVE) {
        const RecResolve *r = pl;
        return target_key(&r->dst, target_key(&r->src, 0x52));
    }
    const uint64_t shader = cs_key(rs);
    return o2n_repeat_hash(&shader, sizeof(shader), 0x43);
}

/* A record of a shown frame, with the present gate on: what it does is
   remembered, a pass at its first record. */
static void unshown_mark(NvnReplayState *rs, uint32_t op, const void *pl)
{
    const uint32_t gen = g_shown_gen + 1;
    const uint32_t part = un_part(op, pl);
    bool evicted = false;
    if (part == UN_PASS) {
        if (rs->pass.gen == gen) {
            return;
        }
        rs->pass.gen = gen;
        evicted = o2n_repeat_seen(&g_rep, rs->pass.key, gen);
        if (g_nvn_gate.nkeep && o2n_repeat_seen(&g_rep_rt, rs->pass.rt_key, gen)) {
            evicted = true;
        }
    } else if (part == UN_CS || part == UN_CLEAR || part == UN_RESOLVE) {
        evicted = o2n_repeat_seen(&g_rep, part_key(rs, part, pl), gen);
    }
    if (!evicted) {
        return;
    }
    if (!g_un_evicted++) {
        O2N_INFO("NVN: present gate: the %u keys of work that shown frames repeat fill their "
                 "table, and one of the last shown frame had to go: frames not shown may now run "
                 "work they could leave out (the present gate summary counts this)",
                 O2N_REPEAT_SLOTS);
    }
}

/* New work, which frames not shown run even with present_gate_keep: a pass or
   texture clear that was in none of the last UNSHOWN_NEW shown frames, nor in
   the frames not shown before each of them. Some textures are drawn once and
   then read for a while; left out, old memory would be on the screen. What
   comes in every frame, or in every frame not shown, is new once only.
     Passes go by their targets here (pass.rt_key), not the viewport: a shadow map
   drawn at a viewport that moves would look new in every frame. Window
   textures never count as new: the game takes them in turn, so theirs would
   as well. Neither does compute, which present_gate_keep decides alone: it
   may read targets that a frame not shown has not made. */
#define UNSHOWN_NEW_KEYS 64u
static O2nRepeat g_rep_un; /* what frames not shown did, by the shown frame after them */
/* The new keys of this group of frames not shown: they stay new to its end,
   as a pass may be drawn at several viewports. */
static struct {
    uint64_t key[UNSHOWN_NEW_KEYS];
    uint32_t n, gen;
} g_un_new;
static uint64_t g_un_new_full; /* new keys past UNSHOWN_NEW_KEYS in a group */

/* Is key new work? shown is the table shown frames mark it in. The key counts
   as done by this group from here on. */
static bool unshown_new(const O2nRepeat *shown, uint64_t key)
{
    const uint32_t gen = g_shown_gen + 1;
    if (g_un_new.gen != gen) {
        g_un_new.gen = gen;
        g_un_new.n = 0;
    }
    for (uint32_t i = 0; i < g_un_new.n; i++) {
        if (g_un_new.key[i] == key) {
            return true;
        }
    }
    const bool in_shown = o2n_repeat_age(shown, key, g_shown_gen) <= UNSHOWN_NEW;
    const bool in_unshown = !in_shown && o2n_repeat_age(&g_rep_un, key, gen) <= UNSHOWN_NEW;
    (void)o2n_repeat_seen(&g_rep_un, key, gen);
    if (in_shown || in_unshown) {
        return false;
    }
    if (g_un_new.n < UNSHOWN_NEW_KEYS) {
        g_un_new.key[g_un_new.n++] = key;
    } else {
        g_un_new_full++;
    }
    return true;
}

static bool pass_into_window(const RecRenderTargets *r)
{
    bool into = window_tex(r->depth.tex);
    for (uint32_t i = 0; !into && i < 8 && i < r->ncolor; i++) {
        into = window_tex(r->color[i].tex);
    }
    return into;
}

static bool key_kept(uint64_t key)
{
    for (uint32_t i = 0; i < g_nvn_gate.nkeep; i++) {
        if (g_nvn_gate.keep[i] == key) {
            return true;
        }
    }
    return false;
}

/* Has slot's program a shader of present_gate_keep? Every draw of a frame not
   shown asks, so the answer is kept with the program until it is loaded again
   (pg_keep: 0 not asked, 1 yes, 2 no). */
static bool prog_kept(uint32_t slot)
{
    enum { NOT_ASKED, KEPT, NOT_KEPT };
    NvnProgHost *const p = nvn_prog_host(slot);
    if (!p || p->state != 1) {
        return false;
    }
    if (p->pg_keep == NOT_ASKED) {
        uint32_t i = 0;
        while (i < p->n && !(p->sh[i] && key_kept(p->sh[i]->key))) {
            i++;
        }
        p->pg_keep = i < p->n ? KEPT : NOT_KEPT;
    }
    return p->pg_keep == KEPT;
}

/* The programs bound now: the vertex stage's, and then the pixel shader's. */
static bool keep_draw(const NvnReplayState *rs)
{
    return prog_kept(rs->prog.gfx[DkStage_Vertex]) || prog_kept(rs->prog.gfx[DkStage_Fragment]);
}

/* rs->pass.gen of a pass decided in this group of frames not shown. */
static uint32_t pass_gen_unshown(void)
{
    return g_shown_gen | 0x80000000u;
}

/* Called at the first record of a pass while present_gate_keep is on and the
   frame is not shown. The pass is dropped only if the last shown frame drew
   into the same targets and it is nothing new. A pass that shown frames do
   not repeat has to run: the game may assemble a picture over several frames
   and use it for a long time. */
static bool keep_pass_drops(const NvnReplayState *rs)
{
    const bool window = pass_into_window(&rs->rt.last);
    if (!window && unshown_new(&g_rep_rt, rs->pass.rt_key)) {
        unshown_note_new(pass_tex(&rs->rt.last), false, rs);
        return false;
    }
    const bool alone = !window && !o2n_repeat_streak(&g_rep_rt, rs->pass.rt_key, g_shown_gen);
    /* Work that the last shown frame did not do is named, run or not: it may
       be done once only, and then it is lost, as with a game's own frame
       skip. At the start all of it is new. */
    if (g_shown_gen >= UNSHOWN_WARM &&
        (alone || !o2n_repeat_streak(&g_rep, rs->pass.key, g_shown_gen))) {
        unshown_note_pass(rs, alone);
    }
    return !alone;
}

/* present_gate_keep: of the work above a frame not shown does the dispatches
   and draws of the kept shaders and new work. Those shaders are for what
   cannot wait for a shown frame: a font cache built by compute (each glyph
   once, in the frame that first shows it), blend shapes (made when a model's
   weights change). A kept draw's pass goes without its clears, so it should
   fill its target, like a movie frame converted from YUV planes. */
static bool unshown_keep_drops(NvnReplayState *rs, uint32_t part, uint32_t op, const void *pl)
{
    bool drop = true;
    switch (part) {
    case UN_CS: {
        const uint64_t shader = cs_key(rs);
        drop = !shader || !key_kept(shader);
        if (drop) {
            unshown_note_cs(shader);
        }
        break;
    }
    case UN_CLEAR: {
        const uint64_t key = part_key(rs, UN_CLEAR, pl);
        const uint32_t tex = ((const RecClearTex *)pl)->dst.tex;
        drop = window_tex(tex) || !unshown_new(&g_rep, key);
        if (!drop) {
            unshown_note_new(tex, true, rs);
        } else if (g_shown_gen >= UNSHOWN_WARM && !o2n_repeat_streak(&g_rep, key, g_shown_gen)) {
            unshown_note_clear(tex, false);
        }
        break;
    }
    case UN_PASS:
        if (op != OP_CLEAR_COLOR && op != OP_CLEAR_DS && op != OP_COUNTER && keep_draw(rs)) {
            g_un_ran[UN_DRAW]++;
            return false;
        }
        if (rs->pass.gen == pass_gen_unshown()) {
            return rs->pass.drop;
        }
        rs->pass.gen = pass_gen_unshown();
        rs->pass.drop = drop = keep_pass_drops(rs);
        break;
    default: /* resolves and buffer clears */
        break;
    }
    (drop ? g_un_dropped : g_un_ran)[part]++;
    return drop;
}

/* Does a frame not shown leave this record out? */
static bool unshown_drops(NvnReplayState *rs, uint32_t op, const void *pl)
{
    const uint32_t part = un_part(op, pl);
    if (part == UN_KINDS) {
        return false;
    }
    if (g_nvn_gate.nkeep) {
        return unshown_keep_drops(rs, part, op, pl);
    }
    if (part == UN_BUF) {
        g_un_ran[UN_BUF]++;
        return false;
    }
    if (part == UN_PASS && rs->pass.gen == pass_gen_unshown()) {
        return rs->pass.drop;
    }
    const uint64_t key = part == UN_PASS ? rs->pass.key : part_key(rs, part, pl);
    const uint32_t streak = o2n_repeat_streak(&g_rep, key, g_shown_gen);
    const bool drop = streak >= UNSHOWN_EVERY;
    (drop ? g_un_dropped : g_un_ran)[part]++;
    if (part == UN_PASS) {
        rs->pass.gen = pass_gen_unshown();
        rs->pass.drop = drop;
    }
    if (!streak) {
        if (part == UN_PASS) {
            unshown_note_pass(rs, true);
        } else if (part == UN_CLEAR) {
            unshown_note_clear(((const RecClearTex *)pl)->dst.tex, true);
        } else if (part == UN_CS) {
            unshown_note_cs(cs_key(rs));
        }
    }
    return drop;
}

/* Early lists. With one list for a submit the GPU would have nothing to do
   while a frame is replayed, so the replay of a game's submit sends what it
   has after SPLIT_FIRST_TICKS and then every SPLIT_NEXT_TICKS. A list may end
   at any record: deko3d keeps no GPU state in a command buffer, and the GPU's
   own carries over to the queue's next list. While frame pacing times the
   submit, each list has its own end and start timestamps, or the GPU would
   count as busy while it waits for the next one.
     Once the GPU has done all the queue sent (ring_dry), what there is goes
   after SPLIT_DRY_TICKS already; not at once, as each list is a call to the
   GPU driver. */
#define TICKS_OF_US(us) ((us) * 96u / 5u) /* the system tick has 19.2 MHz */
#define SPLIT_DRY_TICKS TICKS_OF_US(300u)
#define SPLIT_FIRST_TICKS TICKS_OF_US(500u)
#define SPLIT_NEXT_TICKS TICKS_OF_US(1500u)
static bool g_split_off;       /* gpu_list_split off */
static bool g_replay_rare_off; /* gpu_replay_rare off */
static bool g_dry_fence_off;   /* gpu_dry_fence off */

BOOT_SWITCH(o2n_nvn_set_list_split, g_split_off)
BOOT_SWITCH(o2n_nvn_set_replay_rare, g_replay_rare_off)
BOOT_SWITCH(o2n_nvn_set_dry_fence, g_dry_fence_off)

/* Has the GPU done every list the queue sent? The newest list's fence says so
   in one uncached read (no driver call without a timeout), its report maybe
   later. */
static bool ring_dry(QueueRing *r)
{
    const bool fenced = !g_dry_fence_off && r->last_fence_seq == r->seq;
    return (fenced && dkFenceWait(&r->last_fence, 0) == DkResult_Success) ||
           list_passed(r, r->seq - 1) == 1;
}

/* The submit each queue replays: when its last list ended, how many it ended
   early, whether it may, and whether frame pacing times it (its start is
   written, its end is not). */
typedef struct {
    uint64_t t0;
    uint32_t n;
    bool on, timed;
} SubmitSplit;
static SubmitSplit g_split[NVN_MAX_QUEUES];
/* Lists ended early on all queues: all of them, those for a GPU with nothing
   to do, and those of frames not shown. */
static uint64_t g_split_lists, g_split_dry, g_split_lists_un;
/* The game's submits replayed for frames shown [0] and not shown [1]: their
   number, ticks and records, all queues. */
typedef struct {
    uint64_t n, ticks, recs;
} ReplaySum;
static ReplaySum g_rp[2];

static void fp_mark_from(uint8_t from);
static bool fp_mark(NvnQueueHost *q, uint32_t kind);
static bool fp_split_end(NvnQueueHost *q);

/* The timing of q's submit around a gap between two of its lists. If there is
   no room for both marks the open start stays, and the gap counts as busy. */
static bool split_time_stop(NvnQueueHost *q)
{
    return g_split[q - g_nvn.queues].timed && fp_split_end(q);
}

static void split_time_go(NvnQueueHost *q, bool stopped, uint8_t from)
{
    if (stopped) {
        const bool timed = fp_mark(q, O2N_PT_SUBMIT_START);
        g_split[q - g_nvn.queues].timed = timed;
        if (timed) {
            fp_mark_from(from);
        }
    }
}

/* Sends the queue's list and starts the next. */
static void list_split(NvnQueueHost *q)
{
    const bool stopped = split_time_stop(q);
    ring_submit(q);
    ring_begin(q);
    split_time_go(q, stopped, O2N_PT_FROM_SPLIT);
    /* A sync the GPU has passed by now may be all a game thread waits for: it
       need not wait for the rest of this replay as well. */
    (void)o2n_nvn_serve_early();
}

/* The runtime's upscaler inside a submit: the list so far is sent with a
   fence at its end, the upscaler works on its own queue between the two
   fences, and the next list waits for the second. */
static bool up_list_end(NvnQueueHost *q, NvnUpFences *f)
{
    const bool stopped = split_time_stop(q);
    dkCmdBufSignalFence(q->cb, &f->before, true);
    ring_submit(q);
    return stopped;
}

static void up_list_begin(NvnQueueHost *q, NvnUpFences *f, bool ran, bool stopped)
{
    ring_begin(q);
    if (ran) {
        dkCmdBufWaitFence(q->cb, &f->done);
        /* The queue's texture cache may have the picture from before. */
        dkCmdBufBarrier(q->cb, DkBarrier_None, DkInvalidateFlags_Image);
    }
    split_time_go(q, stopped, O2N_PT_FROM_RESUME);
}

static void up_settings_off(void)
{
    g_o2n_gfx.scene_upscale = 0;
    g_o2n_gfx.scene_fxaa = false;
}

/* scene_upscale (o2n_scene_upscale). The game stretches its scene to the
   picture with one small draw. That draw is made at the scene's size, in the
   corner of the target where viewport 0 starts, and the runtime's upscaler
   fills the target from there on its own queue. scene_fxaa puts the runtime's
   FXAA in front (with its bilinear pass for the game's stretch when there is
   no upscaler).
     The draw is known by what it reads and writes: a full-screen triangle or
   quad, viewport 0 over the whole of one colour target, and a fragment
   shader that reads a texture which was made smaller in its place (NvnTexHost
   full_w: lowered by the render size or dynamic resolution) and was first of
   the target's size. The game knows nothing of the smaller size, so the
   shader can only read it by texture coordinates, and a smaller viewport
   gives the same picture smaller. A scene that is not lowered is no stretch,
   and gets no FXAA. */
typedef struct {
    const NvnTexHost *t; /* the target */
    uint32_t w, h;       /* the scene's size, */
    uint32_t src;        /* and its texture slot */
    uint32_t mode;       /* scene_upscale: the upscaler */
    bool fxaa;           /* scene_fxaa: FXAA before it */
} SceneStretch;
static uint32_t g_ss_done; /* stretches the upscaler did */

/* The scene upscaler failed: the game's own stretch from now on, and no
   anti-aliasing where the runtime's FXAA stood in for the game's. */
static void scene_stretch_off(void)
{
    const bool fxaa = g_o2n_gfx.scene_fxaa;
    o2n_up_failed();
    O2N_ERR("NVN: upscale: that error ends it: from now on the game stretches its scene itself%s",
            fxaa ? ", and there is no anti-aliasing, as FXAA goes too" : "");
    up_settings_off();
}

/* A lowered scene has its target's shape but for rounding. A lowered texture
   of another shape is something else, such as a preview panel in a menu. */
static bool scene_shape_ok(uint32_t w, uint32_t h, uint32_t tw, uint32_t th)
{
    const uint64_t fits = ((uint64_t)w * th + tw / 2u) / tw;
    const uint64_t slack = 2u + h / 64u;
    return fits <= h + slack && h <= fits + slack;
}

/* The slot of the lowered scene that s reads for target t, its size in ss;
   0: none. UINT32_MAX: two of different sizes. */
static uint32_t stretch_source(const NvnReplayState *rs, const NvnShader *s, const NvnTexHost *t,
                               SceneStretch *ss)
{
    uint32_t found = 0;
    for (uint32_t k = 0; k < s->ntex; k++) {
        const uint32_t slot = s->tex[k].slot;
        const uint64_t handle = rs->bound.tex[NVN_STAGE_FRAGMENT][slot & 31];
        if ((slot & O2N_PACK_TEX_FROM_IMAGE) || !handle) {
            continue;
        }
        const NvnRegEntry *e = nvn_reg_find(false, (uint32_t)(handle & 0xFFFFFu));
        const NvnTexHost *x = e ? nvn_tex_host(e->slot) : NULL;
        if (!x || !x->ok || x->full_w != t->width || x->full_h != t->height) {
            continue;
        }
        if (found && (x->width != ss->w || x->height != ss->h)) {
            return UINT32_MAX;
        }
        found = e->slot;
        ss->w = x->width;
        ss->h = x->height;
    }
    return found;
}

/* Why a draw that reads the lowered scene is not taken for its stretch. The
   first that holds is the one told. */
enum {
    STRETCH_OK,
    STRETCH_SIZES,
    STRETCH_COLOURS,
    STRETCH_DEPTH,
    STRETCH_LEVEL,
    STRETCH_VIEWPORT,
    STRETCH_LARGER,
    STRETCH_SHAPE,
    STRETCH_WHYS,
};
static const char *const k_stretch_why[STRETCH_WHYS] = {
    [STRETCH_SIZES] = "reads two lowered textures of different sizes",
    [STRETCH_COLOURS] = "has more than one colour target",
    [STRETCH_DEPTH] = "tests or writes depth",
    [STRETCH_LEVEL] = "has a smaller level as its target",
    [STRETCH_VIEWPORT] = "leaves part of the target outside viewport 0",
    [STRETCH_LARGER] = "reads a scene larger than the target",
    [STRETCH_SHAPE] = "reads a picture whose shape differs from the target's",
};

/* A depth target may be bound as long as the draw leaves it alone: then the
   viewport changes nothing about it, and the upscaler writes the colour
   target only. With no depth/stencil state seen it might not. */
static bool depth_in_use(const NvnReplayState *rs)
{
    const DkDepthStencilState *const ds = &rs->depth.state;
    return rs->rt.last.depth.tex && (!rs->depth.set || ds->depthTestEnable ||
                                     ds->depthWriteEnable || ds->stencilTestEnable ||
                                     rs->depth.bounds);
}

/* Is all of texture t under viewport 0? */
static bool viewport_covers(const DkViewport *v, const NvnTexHost *t)
{
    return v->x == 0.0f && v->y == 0.0f && v->width == (float)t->width &&
           v->height == (float)t->height;
}

/* A STRETCH_ value for a draw whose lowered scene ss names. */
static uint32_t stretch_check(const NvnReplayState *rs, const SceneStretch *ss)
{
    const NvnTexHost *const t = ss->t;
    const NvnView *const view = &rs->rt.last.color[0].view;
    if (ss->src == UINT32_MAX) {
        return STRETCH_SIZES;
    }
    if (rs->rt.last.ncolor != 1) {
        return STRETCH_COLOURS;
    }
    if (depth_in_use(rs)) {
        return STRETCH_DEPTH;
    }
    if ((view->set & NVN_VIEW_LEVELS) && view->base_level) {
        return STRETCH_LEVEL;
    }
    if (!viewport_covers(&rs->view.port[0], t)) {
        return STRETCH_VIEWPORT;
    }
    if (!ss->w || !ss->h || ss->w > t->width || ss->h > t->height) {
        return STRETCH_LARGER;
    }
    return scene_shape_ok(ss->w, ss->h, t->width, t->height) ? STRETCH_OK : STRETCH_SHAPE;
}

/* A refused draw says why, twice for each reason. */
static SELDOM void stretch_refused_log(const NvnReplayState *rs, uint32_t count,
                                       const SceneStretch *ss, uint32_t why)
{
    static uint8_t told[STRETCH_WHYS];
    if (told[why] >= 2) {
        return;
    }
    told[why]++;
    const uint32_t depth = rs->rt.last.depth.tex;
    const TexFacts z = tex_facts(depth);
    const DkViewport *const v = &rs->view.port[0];
    O2N_INFO_LONG("NVN: upscale: the game's own stretch stays for a draw of %u vertices that "
                  "reads a lowered scene (%ux%u) into texture %u (%ux%u), because %s "
                  "(viewport 0 %d,%d %dx%d; depth target %u %ux%u, depth/stencil state %s: "
                  "test %u write %u stencil %u, bounds %u)",
                  count, ss->w, ss->h, rs->rt.last.color[0].tex, ss->t->width, ss->t->height,
                  k_stretch_why[why], (int)v->x, (int)v->y, (int)v->width, (int)v->height, depth,
                  z.w, z.h, rs->depth.set ? "seen" : "not seen",
                  (unsigned)rs->depth.state.depthTestEnable,
                  (unsigned)rs->depth.state.depthWriteEnable,
                  (unsigned)rs->depth.state.stencilTestEnable, (unsigned)rs->depth.bounds);
}

/* The full-size texture a stretch could go into, NULL for a draw that cannot
   be one. Asked at every draw while the scene upscaler is on. */
static inline const NvnTexHost *stretch_target(const NvnReplayState *rs, uint32_t count,
                                               uint32_t instances)
{
    if (count > 6 || instances != 1 || !rs->rt.set || !rs->rt.last.ncolor) {
        return NULL;
    }
    const NvnTexHost *const t = nvn_tex_host(rs->rt.last.color[0].tex);
    return t && t->ok && !t->full_w ? t : NULL;
}

/* Is this draw the scene's stretch? */
static bool scene_stretch_find(const NvnReplayState *rs, uint32_t count, uint32_t instances,
                               SceneStretch *ss)
{
    const NvnTexHost *const t = stretch_target(rs, count, instances);
    const NvnShader *const s =
        t ? prog_stage_shader(rs->prog.gfx[DkStage_Fragment], DkStage_Fragment) : NULL;
    if (!s) {
        return false;
    }
    ss->t = t;
    ss->w = ss->h = 0;
    ss->src = stretch_source(rs, s, t, ss);
    if (!ss->src) {
        return false;
    }
    const uint32_t why = stretch_check(rs, ss);
    if (why != STRETCH_OK) {
        stretch_refused_log(rs, count, ss, why);
    }
    return why == STRETCH_OK;
}

static O2nUpRect whole_rect(uint32_t w, uint32_t h)
{
    return (O2nUpRect){0, 0, w, h};
}

/* Texture t, and the part of it a job reads or draws. */
static NvnUpPicture up_picture(const NvnTexHost *t, O2nUpRect part)
{
    return (NvnUpPicture){
        .img = &t->img, .format = t->format, .w = t->width, .h = t->height, .part = part};
}

/* From the scene's corner of the target to all of it. */
static NvnUpWork scene_work(const SceneStretch *ss)
{
    return (NvnUpWork){.mode = ss->mode,
                       .fxaa = ss->fxaa,
                       .from = up_picture(ss->t, whole_rect(ss->w, ss->h)),
                       .to = up_picture(ss->t, whole_rect(ss->t->width, ss->t->height))};
}

/* The guarded calls into the upscaler are functions of their own: after a
   jump back no local of theirs is read. */
static __attribute__((noinline)) bool scene_ready(const SceneStretch *ss)
{
    const NvnUpWork work = scene_work(ss);
    NvnGuard guard;
    if (GUARD_TRY(&guard)) {
        guard_log("the scene upscaler's set-up");
        scene_stretch_off();
        return false;
    }
    const bool ok = o2n_up_scene_ready(&work);
    GUARD_END(&guard);
    if (!ok) {
        /* The upscaler has said why. */
        if (ss->fxaa) {
            ONCE("NVN: upscale: no FXAA (the game's scene has no anti-aliasing); it is stretched "
                 "as the game does it");
        }
        up_settings_off();
    }
    return ok;
}

static __attribute__((noinline)) bool scene_run(const SceneStretch *ss, NvnUpFences *f)
{
    const NvnUpWork work = scene_work(ss);
    NvnGuard g;
    if (GUARD_TRY(&g)) {
        guard_log("the scene upscaler");
        scene_stretch_off();
        return false;
    }
    const bool ok = o2n_up_scene(&work, f);
    GUARD_END(&g);
    return ok;
}

/* The part of a run of n from at on that lies below end. */
static uint32_t run_below(uint32_t at, uint32_t n, uint32_t end)
{
    const uint32_t room = at < end ? end - at : 0;
    return n < room ? n : room;
}

/* Viewport 0, and scissor 0 if the game set one, end at the scene's size. */
static void scene_area_set(DkCmdBuf cb, const NvnReplayState *rs, const SceneStretch *ss)
{
    DkViewport area = rs->view.port[0];
    area.width = (float)ss->w;
    area.height = (float)ss->h;
    dkCmdBufSetViewports(cb, 0, &area, 1);
    if (!rs->view.scissor0_set) {
        return;
    }
    const DkScissor *const now = &rs->view.scissor0;
    const DkScissor cut = {.x = now->x,
                           .y = now->y,
                           .width = run_below(now->x, now->width, ss->w),
                           .height = run_below(now->y, now->height, ss->h)};
    dkCmdBufSetScissors(cb, 0, &cut, 1);
}

/* The first stretch the upscaler took. */
static void scene_stretch_note(const RecRenderTargets *rt, const SceneStretch *ss)
{
    const NvnTexHost *from = nvn_tex_host(ss->src);
    char depth[64] = "";
    if (rt->depth.tex) {
        o2n_snprintf(depth, sizeof(depth),
                     "; depth target %u is bound, but no depth is read or written", rt->depth.tex);
    }
    O2N_INFO("NVN: upscale: found where the game stretches its scene, texture %u (%ux%u, made as "
             "%ux%u), into texture %u (%ux%u, format 0x%x%s). In its place runs %s",
             ss->src, ss->w, ss->h, from ? from->full_w : 0u, from ? from->full_h : 0u,
             rt->color[0].tex, ss->t->width, ss->t->height, ss->t->format, depth,
             o2n_up_passes(ss->mode, ss->fxaa));
}

/* Before a draw: true if it is the stretch and the upscaler takes it. The
   draw then covers the scene's size only. */
static bool scene_stretch_begin(NvnQueueHost *q, uint32_t count, uint32_t instances,
                                SceneStretch *ss)
{
    if (!scene_stretch_find(&q->rs, count, instances, ss)) {
        return false;
    }
    ss->mode = g_o2n_gfx.scene_upscale;
    ss->fxaa = g_o2n_gfx.scene_fxaa;
    switch (ss->t->format) {
    case NVN_FORMAT_RGBA8:
    case NVN_FORMAT_RGBA8_SRGB: /* the targets nvn_upscale.c has */
        break;
    default:
        ONCE("NVN: upscale: the scene upscaler cannot write the format 0x%x of the target the game "
             "stretches its scene into: the game's own stretch stays%s",
             ss->t->format, ss->fxaa ? ", without FXAA" : "");
        return false;
    }
    if (!scene_ready(ss)) {
        return false;
    }
    scene_area_set(q->cb, &q->rs, ss);
    if (!g_ss_done) {
        scene_stretch_note(&q->rs.rt.last, ss);
    }
    return true;
}

/* After it: viewport and scissor as they were, then the upscaler. */
static void scene_stretch_end(NvnQueueHost *q, const SceneStretch *ss)
{
    dkCmdBufSetViewports(q->cb, 0, &q->rs.view.port[0], 1);
    if (q->rs.view.scissor0_set) {
        dkCmdBufSetScissors(q->cb, 0, &q->rs.view.scissor0, 1);
    }
    static NvnUpFences f;
    const bool stopped = up_list_end(q, &f);
    const bool ran = scene_run(ss, &f);
    up_list_begin(q, &f, ran, stopped);
    if (ran) {
        g_ss_done++;
    } else {
        ONCE("NVN: upscale: a draw was made small for the scene upscaler, which then failed: in "
             "this frame the scene fills only a corner");
    }
}

/* The DLSS stand-in's copy (nvnCommandBufferEvaluateDlss in nvn.c, marked
   REC_T2T_DLSS) through the upscaler: from the network's input to its output,
   FXAA first with scene_fxaa. An evaluation that does not enlarge gets the
   FXAA alone, or stays the copy. */
static void dlss_off(const char *what)
{
    guard_log(what);
    O2N_ERR("NVN: upscale: that error turned it off; what stands in for DLSS copies with a filter "
            "as before");
    o2n_up_failed();
    up_settings_off();
}

static __attribute__((noinline)) bool dlss_ready(const NvnUpWork *w)
{
    NvnGuard g;
    if (GUARD_TRY(&g)) {
        dlss_off("the DLSS stand-in's upscaler set-up");
        return false;
    }
    const bool ok = o2n_up_dlss_ready(w);
    GUARD_END(&g);
    return ok;
}

static __attribute__((noinline)) bool dlss_run(const NvnUpWork *w, NvnUpFences *f)
{
    NvnGuard g;
    if (GUARD_TRY(&g)) {
        dlss_off("the DLSS stand-in's upscaler");
        return false;
    }
    const bool ok = o2n_up_dlss(w, f);
    GUARD_END(&g);
    return ok;
}

/* What of an evaluation the upscaler cannot take, NULL if nothing. */
static const char *dlss_refused(const RecCopyT2T *r, const NvnTexHost *in, const NvnTexHost *out)
{
    if (!in || !out || !in->ok || !out->ok) {
        return "a texture without an image";
    }
    if (in->cut || out->cut) {
        return "a texture with levels left out (texture_size)";
    }
    if (in->buffer || out->buffer || in->target != NVN_TARGET_2D ||
        out->target != NVN_TARGET_2D) {
        return "a texture that is not 2D";
    }
    if (in->samples > 1 || out->samples > 1) {
        return "a multisampled texture";
    }
    if (r->src.view.set || r->dst.view.set) {
        return "a texture view";
    }
    const NvnCopyRegion *s = &r->sr, *d = &r->dr;
    if (s->x < 0 || s->y < 0 || s->width <= 0 || s->height <= 0 || d->x < 0 || d->y < 0 ||
        d->width <= 0 || d->height <= 0) {
        return "an empty or negative rectangle";
    }
    if (s->width > d->width || s->height > d->height) {
        return "an output smaller than its input";
    }
    return NULL;
}

static O2nUpRect region_rect(const NvnCopyRegion *r)
{
    return (O2nUpRect){(uint32_t)r->x, (uint32_t)r->y, (uint32_t)r->width, (uint32_t)r->height};
}

/* False: the caller makes the filtered copy. */
static bool dlss_upscale(NvnQueueHost *q, const RecCopyT2T *r)
{
    const NvnTexHost *const in = nvn_tex_host(r->src.tex), *const out = nvn_tex_host(r->dst.tex);
    const char *why = dlss_refused(r, in, out);
    static uint32_t told;
    if (why && told++ < 4) {
        O2N_INFO("NVN: upscale: the filtered copy stays for a DLSS evaluation (texture %u, %dx%d, "
                 "to texture %u, %dx%d): it has %s",
                 r->src.tex, r->sr.width, r->sr.height, r->dst.tex, r->dr.width, r->dr.height,
                 why);
    }
    if (why) {
        return false;
    }
    const O2nUpRect from = region_rect(&r->sr), to = region_rect(&r->dr);
    const NvnUpWork work = {.mode = g_o2n_gfx.scene_upscale,
                            .fxaa = g_o2n_gfx.scene_fxaa,
                            .from = up_picture(in, from),
                            .to = up_picture(out, to)};
    const bool same_size = from.w == to.w && from.h == to.h;
    if ((same_size && !work.fxaa) || !dlss_ready(&work)) {
        return false;
    }
    static NvnUpFences f;
    const bool stopped = up_list_end(q, &f);
    const bool ran = dlss_run(&work, &f);
    up_list_begin(q, &f, ran, stopped);
    if (!ran) {
        ONCE("NVN: upscale: no upscaler for the DLSS stand-in from %ux%u to %ux%u (formats 0x%x "
             "and 0x%x); the filtered copy does it",
             from.w, from.h, to.w, to.h, in->format, out->format);
    }
    return ran;
}

/* What the record walk does for diagnostics and the capture arming (g_rx),
   before the record itself; the vertex buffer bindings of an armed draw dump
   go through dd_vb alone (rec_begin). */
static __attribute__((noinline)) void rec_extras(NvnQueueHost *q, uint32_t want, uint32_t op,
                                                 const void *pl, uint32_t size)
{
    const bool first_image = want & RX_FIRST;
    if (first_image) {
        rx_set(RX_FIRST, false);
    }
    if (first_image && !g_cap_image_done) {
        cap_image_start();
    }
    if (want & RX_DD) {
        dd_record(q, op, pl, size);
    } else if (want & RX_DD_VB) {
        dd_vb(q, op, pl);
    }
    if (want & RX_DIAG) {
        /* In this order: the watch can change whether a capture runs. */
        const bool watch = g_hl < 3;
        if (watch) {
            hl_watch(q, op, pl);
        }
        const bool capture = g_cap_on;
        if (capture) {
            cap_record(q, op, pl, size);
        }
        const bool passes = g_pass_on;
        if (passes) {
            pass_note(q, op, pl);
        }
    }
}

/* Vertex attribute state: n words of a record (32 at most). deko3d writes
   all 32 attributes at every bind and nothing else touches them on a game's
   queue, so the state this submit sent last needs no second bind, and most
   records are such repeats. A word without a size or type would stop the
   channel with a method error: it goes out as the constant deko3d gives an
   unused attribute. */
static void vattrib_bind(NvnReplayState *rs, DkCmdBuf cb, const uint32_t *words, uint32_t n)
{
    n = n > DK_MAX_VERTEX_ATTRIBS ? DK_MAX_VERTEX_ATTRIBS : n;
    const size_t bytes = n * sizeof(words[0]);
    if (rs->vtx.nattr_sent == n && memcmp(rs->vtx.attr_sent, words, bytes) == 0) {
        g_vs_repeats++;
        return;
    }
    g_vs_sent++;
    memcpy(rs->vtx.attr_sent, words, bytes);
    rs->vtx.nattr_sent = (uint8_t)n;
    bool bad = false;
    for (uint32_t i = 0; i < n; i++) {
        bad |= o2n_nvn_vattrib_bad(words[i]) != 0;
        rs->vtx.attr[i] = o2n_nvn_vattrib_fix(words[i]);
    }
    rs->vtx.nattr = n;
    rs->vtx.ok = 0;
    if (bad) {
        ONCE("NVN: the game describes a vertex attribute with no size or no type (its first word "
             "is 0x%x); it becomes the constant that deko3d has for unused ones",
             words[0]);
    }
    dkCmdBufBindVtxAttribState(cb, (const DkVtxAttribState *)rs->vtx.attr, n);
}

_Static_assert(sizeof(DkBlendState) == sizeof(uint32_t) &&
                   sizeof(DkColorWriteState) == sizeof(uint32_t) &&
                   sizeof(DkScissor) == 4 * sizeof(uint32_t),
               "held.h stores these as words");

/* For the present gate summary, frames not shown: records that took the full
   way, state records held back (o2n/held.h), values sent for them. */
static uint64_t g_un_full, g_held_recs, g_held_sent;

static inline void vbuf_send(DkCmdBuf cb, uint32_t slot, uint64_t addr, uint32_t size)
{
    const DkBufExtents e = {addr, size};
    dkCmdBufBindVtxBuffers(cb, slot, &e, 1);
}

static void stencil_send(DkCmdBuf cb, const NvnReplayState *rs, uint32_t face)
{
    dkCmdBufSetStencil(cb, face ? DkFace_Back : DkFace_Front, rs->depth.stencil_mask[face],
                       rs->depth.stencil_ref[face], rs->depth.stencil_vmask[face]);
}

static void depth_bias_send(DkCmdBuf cb, const uint32_t words[3])
{
    float v[3]; /* the record's order: factor, units, clamp as deko3d's 3, 1, 2 */
    memcpy(v, words, sizeof(v));
    dkCmdBufSetDepthBias(cb, v[1], v[2], v[0]);
}

/* The state a frame not shown has held back, each value once, as its record
   would have sent it. Called before a record that may use the state and at
   the submit's end. A mask of o2n/held.h is 0 when its kind is not held. */
static __attribute__((noinline)) void held_send(NvnQueueHost *q)
{
    DkCmdBuf cb = q->cb;
    O2nHeld *const h = &q->rs.held;
    uint32_t sent = 0;
    for (uint32_t m = h->vbuf; m; m &= m - 1, sent++) {
        const uint32_t s = (uint32_t)__builtin_ctz(m);
        vbuf_send(cb, s, h->vbuf_addr[s], h->vbuf_size[s]);
    }
    if (h->held & O2N_HELD_VATTRIB) {
        vattrib_bind(&q->rs, cb, h->attrib, h->nattrib);
        sent++;
    }
    for (uint32_t m = h->blend; m; m &= m - 1, sent++) {
        const uint32_t t = (uint32_t)__builtin_ctz(m);
        DkBlendState state;
        _Static_assert(sizeof(state) <= sizeof(h->blend_word[t]), "a blend state in its word");
        memcpy(&state, &h->blend_word[t], sizeof(state));
        bind_blend(cb, t, &state);
    }
    if (h->held & O2N_HELD_CHMASK) {
        const DkColorWriteState w = {h->chmask};
        dkCmdBufBindColorWriteState(cb, &w);
        sent++;
    }
    for (uint32_t m = h->stencil; m; m &= m - 1, sent++) {
        stencil_send(cb, &q->rs, (uint32_t)__builtin_ctz(m));
    }
    if (h->held & O2N_HELD_DEPTH_BIAS) {
        depth_bias_send(cb, h->depth_bias);
        sent++;
    }
    for (uint32_t m = h->scissor; m; m &= m - 1, sent++) {
        const uint32_t s = (uint32_t)__builtin_ctz(m);
        DkScissor sc;
        memcpy(&sc, h->scissor_rect[s], sizeof(sc));
        dkCmdBufSetScissors(cb, s, &sc, 1);
    }
    g_held_sent += sent;
    o2n_held_sent(h);
}

/* A frame that is not shown leaves out nearly every draw, but its state and
   binding records, most of the frame, are still replayed. This table says
   what each kind of record means there. 0 is the careful answer: the record
   may use the GPU's state or does work (a draw that runs, a clear, a copy, a
   barrier, a fence, an event, a target bind), so held state goes out first. */
enum {
    NS_WORK = 0,
    /* Only noted; the next draw or dispatch sends it (flush_bindings). */
    NS_BIND,
    /* Held back (o2n/held.h). Allowed because the deko3d call writes whole
       groups of 3D engine registers no other record of the frame reads or
       writes (deko3d 0.5.0, engine_3d.def): vertex buffer start and limit
       0x701 + 4 i and 0x7C0, attributes 0x458..0x477, blend 0x780..0x7BF,
       colour write masks 0x680..0x687, stencil masks and reference
       0x3D5..0x3D7 and 0x4E5..0x4E7, polygon offset 0x55B, 0x56F, 0x61F,
       scissors 0x381 + 4 i. */
    NS_HOLD,
    /* Sent at once, past held state that came earlier: its registers are
       other ones, and its macros read nothing but their own arguments and
       registers (colour, depth and stencil tests, the rasterizer,
       multisample, depth bounds, stream strides and divisors, viewports and
       depth ranges with the runtime's support constants, programs). */
    NS_SET,
    /* OP_STATE: NS_SET or NS_WORK by its tag (state_only). */
    NS_TAGGED,
    /* A draw: NS_WORK, or nothing at all in a pass that is left out. */
    NS_DRAW,
};
static const uint8_t k_un_kind[OP_COUNT] = {
    [OP_UBO] = NS_BIND,
    [OP_SSBO] = NS_BIND,
    [OP_TEXTURE] = NS_BIND,
    [OP_IMAGE] = NS_BIND,
    [OP_SEP_TEXTURE] = NS_BIND,
    [OP_SEP_SAMPLER] = NS_BIND,

    [OP_VBUF] = NS_HOLD,
    [OP_VATTRIB] = NS_HOLD,
    [OP_BLEND] = NS_HOLD,
    [OP_CHMASK] = NS_HOLD,
    [OP_STENCIL] = NS_HOLD,
    [OP_POLY_OFFSET] = NS_HOLD,
    [OP_SCISSORS] = NS_HOLD,

    [OP_COLOR] = NS_SET,
    [OP_DEPTH_STENCIL] = NS_SET,
    [OP_POLYGON] = NS_SET,
    [OP_RAST_DISCARD] = NS_SET,
    [OP_MULTISAMPLE] = NS_SET,
    [OP_DEPTH_BOUNDS] = NS_SET,
    [OP_VSTREAM] = NS_SET,
    [OP_VIEWPORTS] = NS_SET,
    [OP_DEPTH_RANGES] = NS_SET,
    [OP_PROGRAM] = NS_SET,

    [OP_STATE] = NS_TAGGED,

    [OP_DRAW] = NS_DRAW,
    [OP_DRAW_IDX] = NS_DRAW,
    [OP_DRAW_INDIRECT] = NS_DRAW,
    [OP_DRAW_IDX_INDIRECT] = NS_DRAW,
    [OP_MULTI_DRAW_COUNT] = NS_DRAW,
};

/* An OP_STATE record that does nothing but set state. The others: a discard,
   a depth resolve, the conservative raster dilate (it waits for idle), the
   render condition and tags not known here. */
static inline bool state_only(const RecWords *r)
{
    const uint32_t work = 1u << ST_DILATE | 1u << ST_DISCARD_COLOR | 1u << ST_DISCARD_DS |
                          1u << ST_RESOLVE_DEPTH;
    if (r->n == 0) {
        return true; /* sends nothing */
    }
    const uint32_t tag = r->words[0];
    return tag >= ST_ALPHA_REF && tag <= ST_PROVOKING && !(work >> tag & 1);
}
_Static_assert(ST_PROVOKING < 32, "state_only keeps the tags in a word");

/* The kind of a record, an OP_STATE one by its tag. */
static inline uint32_t un_kind(uint32_t op, const void *pl)
{
    uint32_t k = op < OP_COUNT ? k_un_kind[op] : NS_WORK;
    if (k == NS_TAGGED) {
        k = state_only(pl) ? NS_SET : NS_WORK;
    }
    return k;
}

/* The commands SetRenderEnable(FALSE) and the NVN 2 compute and copy enables
   drop: a bit of rec_gate's mask for each op (which commands the hardware's
   render enable covers is not known). */
enum { GATE_RENDER = 1, GATE_COMPUTE = 2, GATE_COPY = 4 };
static const uint8_t k_gate[OP_COUNT] = {
    [OP_CLEAR_COLOR] = GATE_RENDER,
    [OP_CLEAR_DS] = GATE_RENDER,
    [OP_CLEAR_TEX] = GATE_RENDER,
    [OP_DRAW] = GATE_RENDER,
    [OP_DRAW_IDX] = GATE_RENDER,
    [OP_DRAW_INDIRECT] = GATE_RENDER,
    [OP_DRAW_IDX_INDIRECT] = GATE_RENDER,
    [OP_MULTI_DRAW_COUNT] = GATE_RENDER,
    [OP_DISPATCH] = GATE_COMPUTE,
    [OP_DISPATCH_INDIRECT] = GATE_COMPUTE,
    [OP_COPY_BUF] = GATE_COPY,
    [OP_COPY_B2T] = GATE_COPY,
    [OP_COPY_T2B] = GATE_COPY,
    [OP_COPY_T2T] = GATE_COPY,
    [OP_CLEAR_BUF] = GATE_COPY,
};

/* Past half of the ring a list ends at the next record: it must never come
   round to slices it still uses, which have no fence yet. Lists already
   finished stay valid across dkCmdBufClear. */
static inline bool ring_half(const QueueRing *ring)
{
    return ring->ntouched >= ring->nslices / 2;
}

/* The work between records that need not come at every one: at each 32nd the
   early lists are timed and game threads are served, and a list that has
   used half the ring ends whenever that is seen. */
static __attribute__((noinline)) void rec_between(NvnQueueHost *q)
{
    const uint32_t qi = (uint32_t)(q - g_nvn.queues);
    QueueRing *ring = &g_rings[qi];
    const bool nth = (q->records & 31) == 0;
    if (nth && g_split[qi].on) {
        const uint64_t now = armGetSystemTick(), age = now - g_split[qi].t0;
        const uint64_t limit = g_split[qi].n ? SPLIT_NEXT_TICKS : SPLIT_FIRST_TICKS;
        const bool idle_gpu =
            age < limit && age >= SPLIT_DRY_TICKS && ring->seq && ring_dry(ring);
        if (age >= limit || idle_gpu) {
            g_split_lists++;
            g_split_lists_un += q->rs.unshown != 0;
            g_split_dry += idle_gpu;
            list_split(q);
            g_split[qi].n++;
            g_split[qi].t0 = now;
        }
    }
    if (ring_half(ring)) {
        static uint32_t told;
        list_split(q);
        if (told++ < 4) {
            O2N_INFO("NVN: queue %u: a submit went to the GPU in parts, with over %u KiB of deko3d "
                     "commands",
                     qi + 1, ring->nslices / 2 * RING_SLICE >> 10);
        }
    }
    /* A game thread may wait for a call that can go ahead of queued work (a
       texture set-up while a long submit replays): it gets its answer within
       32 records instead of at the next early list, up to 1.5 ms later. With
       nobody waiting this is one load. */
    if (nth) {
        (void)o2n_nvn_serve_early();
    }
}

/* The checks that only matter with an armed clear, a render, compute or copy
   enable that is off, the present gate, or a frame not shown. False: the
   record is left out. */
static inline __attribute__((always_inline)) bool rec_gate(NvnQueueHost *q, uint32_t rx,
                                                           uint32_t op, const void *pl)
{
    NvnReplayState *const rs = &q->rs;
    if (g_cs.armed && !cs_keeps(op)) {
        if (op < OP_COUNT) {
            g_cs_disarm[op]++;
        }
        o2n_cs_reset(&g_cs);
    }
    const uint32_t off = (rs->render_off ? GATE_RENDER : 0) |
                         (rs->compute_off ? GATE_COMPUTE : 0) | (rs->copy_off ? GATE_COPY : 0);
    if (op < OP_COUNT && (k_gate[op] & off)) {
        o2n_cs_reset(&g_cs);
        return false;
    }
    if (!rs->unshown) {
        if (rs->pgate) {
            unshown_mark(rs, op, pl);
        }
        return true;
    }
    const bool drop = unshown_drops(rs, op, pl);
    if (rx & RX_DD) {
        dd_gate(q, op, drop);
    }
    if (drop) {
        g_pg_dropped++;
        o2n_cs_reset(&g_cs);
        return false;
    }
    if (rs->held.held) {
        const uint32_t k = un_kind(op, pl);
        if (k == NS_WORK || k == NS_DRAW) {
            held_send(q);
        }
    }
    return true;
}

/* The work around a record of a frame not shown can mostly be left out: with
   no diagnostics, draw dump or armed clear, and nothing due between records,
   every check of the full way is false or empty for state and bindings
   (unshown_drops lets them through without a side effect) and for a draw
   whose pass has been decided. */
enum { NS_FULL, NS_RUN, NS_LEFT_OUT };
static inline uint32_t un_short(const NvnQueueHost *q, const QueueRing *ring, uint32_t rx,
                                uint32_t op, const void *pl)
{
    const NvnReplayState *rs = &q->rs;
    if ((rx & ~RX_FR) || g_cs.armed || (q->records & 31) == 0 || ring_half(ring)) {
        return NS_FULL;
    }
    switch (un_kind(op, pl)) {
    case NS_BIND:
    case NS_HOLD:
    case NS_SET:
        return NS_RUN;
    case NS_DRAW:
        return rs->pass.drop && !rs->render_off &&
                       rs->pass.gen == pass_gen_unshown() &&
                       !(g_nvn_gate.nkeep && keep_draw(rs))
                   ? NS_LEFT_OUT
                   : NS_FULL;
    default:
        return NS_FULL;
    }
}

/* All that comes before a record's own command. False: the record ends here.
   What every record pays is kept to a few loads and tests; the rest is out
   of line or behind one test. */
static inline __attribute__((always_inline)) bool rec_begin(NvnQueueHost *q, uint32_t op,
                                                            const void *pl, uint32_t size)
{
    NvnReplayState *rs = &q->rs;
    const QueueRing *ring = &g_rings[q - g_nvn.queues];
    const uint32_t rx = __atomic_load_n(&g_rx.bits, __ATOMIC_RELAXED);
    q->records++;
    if (rx & RX_FR) {
        fr_put(q, op, pl, size);
    }
    if (rs->unshown) {
        const uint32_t way = un_short(q, ring, rx, op, pl);
        if (way != NS_FULL) {
            g_rec_op = op;
            g_rec_index = q->records;
            g_pg_dropped += way == NS_LEFT_OUT;
            return way == NS_RUN;
        }
    }
    if (rx & RX_SLOW) {
        rec_extras(q, rx, op, pl, size);
    } else if ((rx & RX_DD_VB) && (op == OP_VBUF || op == OP_VSTREAM)) {
        dd_vb(q, op, pl);
    }
    g_rec_op = op;
    g_rec_index = q->records;
    if (__builtin_expect((q->records & 31) == 0 || ring_half(ring), 0)) {
        rec_between(q);
    }
    /* rs->rare is one word over the flags rec_gate looks at: with none set
       and no clear armed it would find nothing to do. */
    if (__builtin_expect(rs->rare != 0 || g_cs.armed || g_replay_rare_off, 0)) {
        g_un_full += rs->unshown;
        return rec_gate(q, rx, op, pl);
    }
    return true;
}

/* A stage's resource changed: the next draw (that stage) and the next
   dispatch send their bindings again. */
static inline void stage_changed(NvnReplayState *rs, uint32_t stage)
{
    rs->prog.dirty |= gstage_bit(stage);
    rs->dirty |= NVN_DIRTY_GFX | NVN_DIRTY_COMPUTE;
}

/* The size a target is bound at; if it is not that of the first one
   (g_rt_w, g_rt_h) that is noted. which: as rt_mismatch has it. */
static inline Size2 target_size_check(const RecTarget *t, int which)
{
    Size2 s;
    target_size(t, &s.w, &s.h);
    if (s.w != g_rt_w || s.h != g_rt_h) {
        rt_mismatch(g_rt_w, g_rt_h, s.w, s.h, which);
    }
    return s;
}

/* What the diagnostics and SaltyNX want to know of the targets just bound. */
static inline void targets_sizes(const RecRenderTargets *r, uint32_t n, bool has_depth)
{
    g_rt_scene = n && has_depth;
    target_size(n ? &r->color[0] : &r->depth, &g_rt_w, &g_rt_h);
    for (uint32_t i = 1; i < n; i++) {
        (void)target_size_check(&r->color[i], (int)i);
    }
    /* Alone the depth target is the first, and is its own size. */
    const Size2 depth = has_depth ? target_size_check(&r->depth, -1) : (Size2){0, 0};
    o2n_saltynx_bind(n != 0, depth.w, depth.h);
}

/* Render targets. */
static inline void op_targets(NvnQueueHost *q, const RecRenderTargets *r)
{
    NvnReplayState *rs = &q->rs;
    TargetViews v;
    rt_views(r, &v);
    const uint32_t n = v.n;
    const bool has_depth = v.has_depth;
    /* The targets until now were drawn into and others follow with no barrier
       of the game's between, though the draws after may sample what was
       written (a half-size mask, drawn and then read by the scene pass).
       gpu_target_barrier adds what the Switch 1 driver sends for
       ORDER_FRAGMENTS | INVALIDATE_TEXTURE; each one is a full GPU wait. */
    if (rs->rt.written && g_target_barrier) {
        dkCmdBufBarrier(q->cb, DkBarrier_Fragments, DkInvalidateFlags_Image);
        g_tb_added++;
    }
    rs->rt.written = 0;
    rt_bind(q->cb, rs, r, v.list, n, has_depth ? &v.depth : NULL);
    if (has_depth) {
        wlog_tex(q, W_DEPTH, r->depth.tex, &r->depth.view, NULL);
        depth_seen_note(q, r->depth.tex);
    }
    for (uint32_t i = 0; i < n; i++) {
        const RecTarget *t = &r->color[i];
        color_seen_note(q, t->tex, &t->view);
        wlog_tex(q, W_COLOR, t->tex, &t->view, NULL);
        static bool slice_told;
        const uint32_t slice = view_slice(t);
        if (slice && !slice_told) {
            slice_told = true; /* a note: o2nCmdBufSetColorTargetLayer binds the slice */
            O2N_INFO("NVN: the game draws into 3D texture %u, beginning with slice %u (the base "
                     "layer it gave)",
                     t->tex, slice);
        }
    }
    /* Kept to be bound again after a texture clear, with each slot's
       generation: 0 the depth target, then the colours. */
    rs->rt.last = *r;
    rs->rt.set = 1;
    memset(rs->rt.last_gen, 0, sizeof(rs->rt.last_gen));
    const NvnTexHost *h = nvn_tex_host(r->depth.tex);
    if (h) {
        rs->rt.last_gen[0] = h->gen;
    }
    for (uint32_t i = 0; i < 8 && i < r->ncolor; i++) {
        if ((h = nvn_tex_host(r->color[i].tex)) != NULL) {
            rs->rt.last_gen[i + 1] = h->gen;
        }
    }
    pass_targets(rs, r);
    if (g_clear_skip) {
        RecRenderTargets same; /* r as the clear skip compares it */
        cs_targets(r, &same);
        const bool was = g_cs.armed;
        o2n_cs_bind(&g_cs, &same, sizeof(same));
        g_cs_disarm[CS_WHY_BIND] += was && !g_cs.armed;
        g_cs_bound = true;
    }
    targets_sizes(r, n, has_depth);
    fp_bind(q, r, n, has_depth);
}

static inline void op_viewports(NvnQueueHost *q, const RecFloats *r)
{
    NvnReplayState *rs = &q->rs;
    _Static_assert(offsetof(DkViewport, near) == 4 * sizeof(float), "x, y, width, height first");
    const float *v = r->v;
    for (uint32_t i = r->first, end = r->first + r->n; i < end && i < 16; i++, v += 4) {
        memcpy(&rs->view.port[i], v, 4 * sizeof(float)); /* the depth range stays */
        rs->view.port_set |= (uint16_t)(1u << i);
        o2n_saltynx_viewport(v[0], v[1], v[2], v[3]);
    }
    dkCmdBufSetViewports(q->cb, r->first, &rs->view.port[r->first], r->n);
    if (r->first != 0) {
        return;
    }
    const float w = rs->view.port[0].width, h = rs->view.port[0].height;
    if (r->n) {
        vp_seen((uint32_t)w, (uint32_t)h);
        pass_key_update(rs);
    }
    if (g_support && w > 0 && h > 0) {
        const float scale[8] = {2.0f / w, 2.0f / h, 1.0f, 0.0f, w, h, 1.0f, 0.0f};
        dkCmdBufPushConstants(q->cb, dkMemBlockGetGpuAddr(g_support), SUPPORT_SIZE, 0x90,
                              sizeof(scale), scale);
    }
}

static inline void op_depth_ranges(NvnQueueHost *q, const RecFloats *r)
{
    NvnReplayState *rs = &q->rs;
    const float *v = r->v;
    for (uint32_t i = r->first, end = r->first + r->n; i < end && i < 16; i++, v += 2) {
        rs->view.port[i].near = v[0];
        rs->view.port[i].far = v[1];
    }
    dkCmdBufSetViewports(q->cb, r->first, &rs->view.port[r->first], r->n);
}

static inline __attribute__((always_inline)) void op_scissors(NvnQueueHost *q, const RecInts *r)
{
    NvnReplayState *rs = &q->rs;
    DkScissor s[16];
    const uint32_t n = r->n < 16 ? r->n : 16;
    const int32_t *v = r->v;
    for (uint32_t i = 0; i < n; i++, v += 4) {
        o2n_saltynx_scissor(v[0], v[1], v[2], v[3]);
        uint32_t c[4];
        for (uint32_t k = 0; k < 4; k++) {
            c[k] = v[k] > 0 ? (uint32_t)v[k] : 0;
        }
        memcpy(&s[i], c, sizeof(c));
        if (r->first + i < 16) {
            rs->view.scissor[r->first + i] = s[i];
        }
    }
    if (rs->unshown &&
        o2n_held_scissors(&rs->held, r->first, (const uint32_t(*)[4])(const void *)s, n)) {
        g_held_recs++;
    } else {
        if (rs->unshown && rs->held.held) {
            held_send(q); /* past the 16 that can be held: in the game's order */
        }
        dkCmdBufSetScissors(q->cb, r->first, s, n);
    }
    if (!r->first && n) {
        g_cs_scissor = true;
        rs->view.scissor0_set = 1;
        rs->view.scissor0 = s[0];
    }
}

/* Target clears. values is what the clear skip compares: the kind first
   (cs_keeps knows 2 as the depth and stencil clear). */
static inline void op_clear_color(NvnQueueHost *q, const RecClearColor *r)
{
    const uint32_t mask = r->mask & 0xF;
    q->rs.rt.written = 1;
    fp_note(q, false);
    const uint32_t values[7] = {1,          r->index,   mask,      r->rgba[0],
                                r->rgba[1], r->rgba[2], r->rgba[3]};
    if (!cs_repeat(&q->rs, values, 7)) {
        dkCmdBufClearColor(q->cb, r->index, mask, r->rgba);
    }
}

static inline void op_clear_ds(NvnQueueHost *q, const RecClearDs *r)
{
    const bool depth = r->depth_mask != 0;
    const uint8_t stencil = (uint8_t)r->stencil, smask = (uint8_t)r->stencil_mask;
    q->rs.rt.written = 1;
    fp_note(q, false);
    uint32_t values[5] = {2, 0, depth, stencil, smask};
    memcpy(&values[1], &r->depth, sizeof(values[1]));
    if (!cs_repeat(&q->rs, values, 5)) {
        dkCmdBufClearDepthStencil(q->cb, depth, r->depth, smask, stencil);
    }
}

static inline void op_buffer(NvnReplayState *rs, uint32_t op, const RecBuffer *r)
{
    if (r->stage < NVN_STAGES && r->slot < 16) {
        uint64_t *e =
            (op == OP_UBO ? rs->bound.ubo : rs->bound.ssbo)[r->stage][r->slot];
        e[0] = r->addr;
        e[1] = r->size;
        stage_changed(rs, r->stage);
    }
}

static inline void op_push_const(NvnQueueHost *q, const RecPush *r)
{
    NvnReplayState *const rs = &q->rs;
    if (r->compute) {
        rs->dirty |= NVN_DIRTY_COMPUTE;
        memcpy(rs->own.push_cs + r->offset, r->data, r->size);
    } else if (rs->own.gpu) {
        dkCmdBufPushConstants(q->cb, rs->own.gpu + PUSH_GFX_BASE, O2N_PUSH_GROUP, r->offset,
                              r->size, r->data);
    }
}

/* Texture and image handles; each also is a row of the driver's bank 2. */
static inline void op_handle(NvnReplayState *rs, uint32_t op, const RecHandle *r)
{
    const uint32_t st = r->stage, s = r->slot;
    if (st >= NVN_STAGES) {
        return;
    }
    uint32_t row;
    switch (op) {
    case OP_TEXTURE:
        if (s >= 32) {
            stage_changed(rs, st);
            return;
        }
        rs->bound.tex[st][s] = r->handle;
        row = O2N_PACK_C2_TEX;
        break;
    case OP_IMAGE:
        if (s >= 8) {
            stage_changed(rs, st);
            return;
        }
        rs->bound.img[st][s] = r->handle;
        row = O2N_PACK_C2_IMG;
        break;
    default: /* separate textures and samplers */
        if (s >= O2N_PACK_C2_SEP_SLOTS) {
            return;
        }
        if (op == OP_SEP_TEXTURE) {
            rs->bound.sep_tex[st][s] = (uint32_t)r->handle;
            row = O2N_PACK_C2_SEPTEX;
        } else {
            rs->bound.sep_samp[st][s] = (uint32_t)r->handle;
            row = O2N_PACK_C2_SEPSAMP;
        }
        break;
    }
    c2_touch(rs, st, row + 8 * s);
    stage_changed(rs, st);
}

static inline void op_vbuf(NvnQueueHost *q, const RecBuffer *r)
{
    NvnReplayState *const rs = &q->rs;
    const uint32_t slot = r->slot, size = (uint32_t)r->size;
    if (slot >= 16) {
        return;
    }
    note_uncached_buf(r->addr, 1, "vertex");
    if (rs->unshown) {
        o2n_held_vbuf(&rs->held, slot, r->addr, size);
        g_held_recs++;
    } else {
        vbuf_send(q->cb, slot, r->addr, size);
        rs->vtx.addr[slot] = r->addr;
        rs->vtx.ok &= r->addr != 0;
    }
}

/* Stream strides and divisors, two words each: like the attributes, deko3d
   writes all 16 at a bind. */
static inline void op_vstream(NvnQueueHost *q, const RecWords *r)
{
    NvnReplayState *rs = &q->rs;
    const uint32_t n = r->n < 16 ? r->n : 16, bytes = n * 8;
    const bool same = rs->vtx.nstream_sent == n && !memcmp(rs->vtx.stream_sent, r->words, bytes);
    if (same) {
        g_vs_repeats++;
        return;
    }
    rs->vtx.nstream_sent = (uint8_t)n;
    memcpy(rs->vtx.stream_sent, r->words, bytes);
    g_vs_sent++;
    dkCmdBufBindVtxBufferState(q->cb, (const DkVtxBufferState *)r->words, n);
}

static inline void op_blend(NvnQueueHost *q, const RecWords *r)
{
    const uint32_t target = r->words[0] & 7;
    if (q->rs.unshown) {
        o2n_held_blend(&q->rs.held, target, r->words[1]);
        g_held_recs++;
        return;
    }
    DkBlendState b;
    memcpy(&b, &r->words[1], sizeof(b));
    bind_blend(q->cb, target, &b);
}

static inline void op_chmask(NvnQueueHost *q, const RecWords *r)
{
    if (q->rs.unshown) {
        o2n_held_chmask(&q->rs.held, r->words[0]);
        g_held_recs++;
        return;
    }
    const DkColorWriteState w = {r->words[0]};
    dkCmdBufBindColorWriteState(q->cb, &w);
}

static inline void op_depth_stencil(NvnQueueHost *q, const RecWords *r)
{
    NvnReplayState *rs = &q->rs;
    _Static_assert(sizeof(rs->depth.state) == 8, "two words");
    memcpy(&rs->depth.state, r->words, sizeof(rs->depth.state));
    rs->depth.set = 1;
    dkCmdBufBindDepthStencilState(q->cb, &rs->depth.state);
}

/* Polygon state: the four fields of the Switch 2 layout (nvn_abi.h). The
   other bits may hold anything (a state the game never set); a stray fill
   rectangle bit would draw triangles as their bounding boxes. Polygon mode 3
   is fill rectangle, for which the Switch 2 driver sets that bit and Fill. */
static inline void op_polygon(NvnQueueHost *q, const RecWords *r)
{
    const uint32_t w = r->words[0], mode = w >> 3 & 3;
    const bool rects = mode == 3;
    const DkPolygonMode pm = rects ? DkPolygonMode_Fill : (DkPolygonMode)mode;
    DkRasterizerState *s = &q->rs.rast.state;
    dkRasterizerStateDefaults(s);
    s->cullMode = (DkFace)(w & 3);
    s->frontFace = (DkFrontFace)(w >> 2 & 1);
    s->fillRectangleEnable = rects;
    s->polygonModeFront = pm;
    s->polygonModeBack = pm;
    s->depthBiasEnableMask = w >> 15 & 7;
    rast_bind(q->cb, &q->rs);
}

/* n samples as a mode, the largest that fits; fewer than 2: none. */
static DkMsMode ms_mode(uint32_t n, DkMsMode none)
{
    return n >= 8 ? DkMsMode_8x : n >= 4 ? DkMsMode_4x : n >= 2 ? DkMsMode_2x : none;
}

static __attribute__((noinline)) void op_multisample(NvnQueueHost *q, const RecWords *r)
{
    NvnMultisampleState m;
    memcpy(&m, r->words, sizeof(m));
    DkMultisampleState d; /* what NVN has no setting for keeps deko3d's default */
    dkMultisampleStateDefaults(&d);
    d.mode = ms_mode(m.samples, DkMsMode_1x);
    /* NVN SetRasterSamples: more coverage samples than the target has colour
       samples; 0 is the target's own count. */
    if (m.raster_samples > 8) {
        ONCE("NVN: the game wants %u raster samples, more than the 8 of deko3d", m.raster_samples);
    }
    d.rasterizerMode = m.enable ? ms_mode(m.raster_samples, d.mode) : DkMsMode_1x;
    d.coverageModulation = (DkCoverageModulation)(m.coverage_modulation & 3);
    d.coverageToColorOutput = m.coverage_to_color & 7;
    d.coverageToColorEnable = (m.coverage_to_color & NVN_MS_COV2COLOR_ON) != 0;
    d.alphaToCoverageDither = m.a2c_dither;
    d.alphaToCoverageEnable = m.alpha_to_coverage;
    dkCmdBufBindMultisampleState(q->cb, &d);
}

/* The pools' descriptor sets; an address of 0 leaves the one bound. */
static inline void op_pool(NvnQueueHost *q, uint32_t op, const RecPool *r)
{
    if (!r->addr) {
        return;
    }
    uint64_t *bound;
    if (op == OP_TEX_POOL) {
        dkCmdBufBindImageDescriptorSet(q->cb, r->addr, r->n);
        bound = q->rs.bound.tex_pool;
    } else {
        dkCmdBufBindSamplerDescriptorSet(q->cb, r->addr, r->n);
        bound = q->rs.bound.samp_pool;
    }
    bound[0] = r->addr;
    bound[1] = r->n;
}

/* gpu_skip left this draw out: the first ones are described. */
static __attribute__((noinline)) void draw_skipped(NvnQueueHost *q, uint32_t op, const void *pl)
{
    const RecDrawIdx *x = pl;
    if (g_skip_logged < 8) {
        g_skip_logged++;
        if (op == OP_DRAW_IDX) {
            skip_log_idx(q, x, "gpu_skip");
        } else {
            const RecDraw *r = pl;
            O2N_INFO("NVN: gpu_skip: queue %u, a draw of %u instances (from %u) with %u vertices "
                     "(from %u)",
                     queue_index(q) + 1, r->instances, r->base_instance, r->count, r->first);
            skip_log_stages(q, "gpu_skip");
        }
    }
    skip_big(q, x->count, x->instances);
}

/* A direct draw, indexed or not. The two records share the place of the
   fields both have (asserted). */
#define DRAW_FIELD(f) (offsetof(RecDraw, f) == offsetof(RecDrawIdx, f))
_Static_assert(DRAW_FIELD(prim) && DRAW_FIELD(count) && DRAW_FIELD(base_instance) &&
                   DRAW_FIELD(instances) &&
                   offsetof(RecDraw, first) == offsetof(RecDrawIdx, type),
               "op_draw reads both records");
#undef DRAW_FIELD
static inline void op_draw(NvnQueueHost *q, uint32_t op, const void *pl)
{
    const RecDrawIdx *const x = pl; /* without indices: type is the first vertex */
    const bool indexed = op == OP_DRAW_IDX;
    q->rs.rt.written = 1;
    if (!draw_ready(q)) {
        if (g_skip_last) {
            draw_skipped(q, op, pl);
        }
        return;
    }
    if (g_o2n_gfx.diagnostics && indexed && own_first(&q->rs)) {
        skip_log_idx(q, x, "own constants");
    }
    mk_counts(x->count, x->instances);
    SceneStretch ss;
    const bool stretch = (g_o2n_gfx.scene_upscale || g_o2n_gfx.scene_fxaa) &&
                         scene_stretch_begin(q, x->count, x->instances, &ss);
    if (indexed) {
        dkCmdBufBindIdxBuffer(q->cb, (DkIdxFormat)x->type, x->ib);
        note_uncached_buf(x->ib, 2, "index");
    }
    c0_base_instance(q->cb, &q->rs, x->base_instance);
    if (indexed) {
        dkCmdBufDrawIndexed(q->cb, (DkPrimitive)x->prim, x->count, x->instances, 0, x->base_vertex,
                            x->base_instance);
    } else {
        dkCmdBufDraw(q->cb, (DkPrimitive)x->prim, x->count, x->instances, x->type,
                     x->base_instance);
    }
    vp_scene_draw(&q->rs.view.port[0]);
    if (stretch) {
        scene_stretch_end(q, &ss);
    }
    if (g_hls.state == HLS_TAKING) {
        hls_after_draw(q, op, pl);
    }
}

static inline void op_draw_indirect(NvnQueueHost *q, bool indexed, const RecDrawIndirect *r)
{
    q->rs.rt.written = 1;
    (void)draw_indirect_at(q, indexed, r);
}

/* The compute shader of the bound program for a dispatch of these groups
   (NULL: indirect). False: the dispatch does not run (no program that is
   ready, or left out by the bisect or gpu_skip), and that is counted. */
static bool dispatch_shader(NvnQueueHost *q, const uint32_t *groups, NvnShader **out)
{
    const NvnProgHost *p = nvn_prog_host(q->rs.prog.compute);
    const bool loaded = p && p->state == 1;
    if (!loaded) {
        q->skipped_draws++;
        return false;
    }
    NvnShader *cs = NULL;
    for (uint32_t i = p->n; i-- && !cs;) {
        cs = p->sh[i]->dk_stage == DkStage_Compute ? p->sh[i] : NULL;
    }
    *out = cs;
    if (!cs) {
        return true;
    }
    if (g_bisect_phase && bisect_shader(cs)) {
        g_bisect_left_out++;
        return false;
    }
    if (g_skip_n && skip_shader(cs)) {
        if (g_skip_left_out++ == 0) {
            O2N_INFO("NVN: gpu_skip: here the first dispatch goes missing, for a shader in the "
                     "list");
        }
        skip_log_dispatch(q, cs, groups);
        return false;
    }
    return true;
}

/* The compute bindings for a dispatch: sent again when something changed,
   another queue took the slots, or the shader reads its group counts. */
static void dispatch_bind(NvnQueueHost *q, const NvnShader *cs, const uint32_t *groups)
{
    const uint32_t qi = (uint32_t)(q - g_nvn.queues);
    if (c0_cs_groups(cs, groups) || !cs_bound_by(qi)) {
        q->rs.dirty |= NVN_DIRTY_COMPUTE;
    }
    if (q->rs.dirty & NVN_DIRTY_COMPUTE) {
        flush_bindings(q, true);
    } else {
        cs_bound_use(qi);
    }
}

static __attribute__((noinline)) void op_dispatch(NvnQueueHost *q, const RecWords *r)
{
    const uint32_t *g = r->words;
    if (!g[0] || !g[1] || !g[2]) {
        return; /* no work; whether the GPU takes a job with a zero grid size is not known */
    }
    NvnShader *cs;
    if (!dispatch_shader(q, g, &cs)) {
        return;
    }
    dispatch_bind(q, cs, g);
    if (q->rs.sbuf_missing & 2) {
        sbuf_skip(q, "dispatch");
        return;
    }
    if (cs && cs->scratch > q->scratch) {
        oq_big();
        if (big_dispatch(q, cs, g)) {
            q->draws++;
        } else {
            q->skipped_draws++;
        }
        return;
    }
    const uint64_t key = cs ? cs->key : 0;
    compute_order_cs(q, key);
    fp_dispatch(q, key, g);
    mk_mark(q, true);
    const bool timed = oq_start(q, key);
    dkCmdBufDispatchCompute(q->cb, g[0], g[1], g[2]);
    if (timed) {
        oq_end(q);
    }
    q->draws++;
    compute_open(q, key);
}

static __attribute__((noinline)) void op_dispatch_indirect(NvnQueueHost *q, const RecBuffer *r)
{
    if (!r->addr || (r->addr & 3)) {
        q->skipped_draws++;
        return;
    }
    NvnShader *cs;
    if (!dispatch_shader(q, NULL, &cs)) {
        return;
    }
    if (cs && cs->scratch > q->scratch) {
        /* The big-scratch queue wants the grid size, and it is in GPU memory. */
        ONCE("NVN: an indirect dispatch is not run: its shader's scratch is above the 0x%x per "
             "warp of the queue",
             q->scratch);
        q->skipped_draws++;
        return;
    }
    dispatch_bind(q, cs, NULL);
    const uint64_t key = cs ? cs->key : 0;
    compute_order_cs(q, key);
    if (cs && reads_bank(cs, 0)) {
        c0_cs_copy_groups(q->cb, r->addr);
    }
    mk_mark(q, true);
    mk_indirect(q, r->addr);
    const bool timed = oq_start(q, key);
    dkCmdBufDispatchComputeIndirect(q->cb, r->addr);
    if (timed) {
        oq_end(q);
    }
    q->draws++;
    compute_open(q, key);
}

/* The host sync a fence or wait record names, or NULL. */
static inline NvnSyncHost *rec_sync(const RecWords *r)
{
    const uint32_t i = r->words[0] - 1; /* 0 wraps */
    return i < NVN_MAX_SYNCS ? &g_nvn.syncs[i] : NULL;
}

static inline void op_fence(NvnQueueHost *q, const RecWords *r)
{
    NvnSyncHost *s = rec_sync(r);
    if (!s) {
        return;
    }
    if (g_uncached_pools == O2N_CACHED_POOLS_CACHED) {
        /* deko3d writes the L2 back at the next submit only, so with cached
           pools the work before the sync is waited for and written back. */
        dkCmdBufBarrier(q->cb, DkBarrier_Full, DkInvalidateFlags_L2Cache);
    }
    compute_wait(q);
    dkCmdBufSignalFence(q->cb, &s->fence, true);
    __atomic_store_n(&s->state, 1, __ATOMIC_RELEASE);
}

static inline void op_wait(NvnQueueHost *q, const RecWords *r)
{
    NvnSyncHost *s = rec_sync(r);
    if (s && s->state == 1) {
        dkCmdBufWaitFence(q->cb, &s->fence);
    }
}

/* The bytes in GPU memory that region r of a texel buffer covers: its texels
   are one line, so copies to and from it are buffer copies. *t: the texel
   buffer, NULL when the target is none; a size of 0: r does not fit it. */
static uint32_t texel_line(const RecTarget *target, const NvnCopyRegion *r, const NvnTexHost **t,
                           uint64_t *gpu)
{
    const NvnTexHost *h = nvn_tex_host(target->tex);
    *t = h && h->ok && h->buffer && h->tbuf_bpp ? h : NULL;
    if (!*t || r->x < 0 || r->width <= 0 || r->height > 1 || r->depth > 1 ||
        (uint64_t)r->x + (uint64_t)r->width > h->width) {
        return 0;
    }
    *gpu = h->gpu + (uint64_t)r->x * h->tbuf_bpp;
    return (uint32_t)r->width * h->tbuf_bpp;
}

/* The buffer side of a copy with an image. deko3d's rowLength and
   imageHeight are strides in bytes (0: packed), as NVN's row and image
   strides are. */
static DkCopyBuf copy_buf(uint64_t gpu, int64_t row, int64_t image)
{
    return (DkCopyBuf){gpu, row > 0 ? (uint32_t)row : 0, image > 0 ? (uint32_t)image : 0};
}

/* A copy between a buffer and a texture region, in either direction. */
typedef struct {
    const RecTarget *tex;
    const NvnCopyRegion *region;
    uint64_t buf;
    int64_t row, image; /* the buffer's strides */
    uint32_t flags;     /* NVN_COPY_* */
    bool to_buf;
} LinearCopy;

/* The one with a texel buffer in the texture's place, which has no image:
   plain bytes. False: it is a texture. */
static bool copy_texels(NvnQueueHost *q, const LinearCopy *c)
{
    const NvnTexHost *line;
    uint64_t at;
    const uint32_t bytes = texel_line(c->tex, c->region, &line, &at);
    if (bytes) {
        dkCmdBufCopyBuffer(q->cb, c->to_buf ? at : c->buf, c->to_buf ? c->buf : at, bytes);
        return true;
    }
    if (!line) {
        return false;
    }
    static bool told[2];
    if (!told[c->to_buf]) {
        told[c->to_buf] = true;
        O2N_ERR("NVN: copy %s a buffer left out: texels %d+%d (x %d x %d) are not all in the texel "
                "buffer, which has %u",
                c->to_buf ? "to" : "from", c->region->x, c->region->width, c->region->height,
                c->region->depth, line->width);
    }
    return true;
}

/* True: an image was copied. */
static __attribute__((noinline)) bool linear_copy(NvnQueueHost *q, const LinearCopy *c)
{
    fp_note(q, true);
    if (copy_texels(q, c)) {
        return false;
    }
    DkImageView view;
    if (!target_view(c->tex, &view)) {
        static bool told[2];
        if (!told[c->to_buf]) {
            told[c->to_buf] = true;
            O2N_ERR("NVN: skipped: a %s copy, as its texture has no image",
                    c->to_buf ? "texture-to-buffer" : "buffer-to-texture");
        }
        return false;
    }
    const DkCopyBuf buf = copy_buf(c->buf, c->row, c->image);
    const uint32_t flips = copy_flags(c->flags) & DkBlitFlag_Flip_Mask;
    DkImageRect at = rect(c->region);
    at.z += view_slice(c->tex);
    if (c->to_buf) {
        wlog_buf(q, W_BUF, c->buf, 0);
        dkCmdBufCopyImageToBuffer(q->cb, &view, &at, &buf, flips);
    } else {
        wlog_tex(q, W_B2T, c->tex->tex, &c->tex->view, c->region);
        color_seen_note(q, c->tex->tex, &c->tex->view);
        dkCmdBufCopyBufferToImage(q->cb, &buf, &view, &at, flips);
    }
    return true;
}

static __attribute__((noinline)) void op_copy_b2t(NvnQueueHost *q, const RecCopyB2T *r)
{
    const LinearCopy c = {&r->dst, &r->r, r->src, r->row, r->image, r->flags, false};
    (void)linear_copy(q, &c);
}

/* The other way: the game reads a texture region back into a buffer. */
static __attribute__((noinline)) void op_copy_t2b(NvnQueueHost *q, const RecCopyT2B *r)
{
    static uint32_t told;
    const LinearCopy c = {&r->src, &r->r, r->dst, r->row, r->image, r->flags, true};
    if (linear_copy(q, &c) && told++ < 4) {
        const NvnCopyRegion *const from = &r->r;
        O2N_INFO("NVN: the game reads a texture back: texture %u, region %d,%d,%d %dx%dx%d, into "
                 "a buffer with strides %ld/%ld",
                 r->src.tex, from->x, from->y, from->z, from->width, from->height, from->depth,
                 (long)r->row, (long)r->image);
    }
}

/* Texture copies with a block-compressed texture on either side. A region is
   given in texels by NVN. deko3d 0.5.0 hands the numbers of
   dkCmdBufCopyImage to the copy engine as they are, which reads them as
   blocks (BlitCopyEngine multiplies x and width by a block's bytes); deko3d
   converts only in its buffer copies. So the conversion is done here, for
   each side with its own block size, and that also makes raw copies fit
   between a compressed texture and one with a texel for each block.
   dkCmdBufBlitImage would not help, because it replaces the source origin by
   the one of the destination. */
static void copy_blocks(NvnQueueHost *q, const RecCopyT2T *r, CopySide *src, CopySide *dst)
{
    src->r = block_rect(src->r, src->bw, src->bh);
    dst->r = block_rect(dst->r, dst->bw, dst->bh);
    DkImageRect *const sr = &src->r, *const dr = &dst->r;
    if (sr->width != dr->width || sr->height != dr->height) {
        ONCE("NVN: a copy between block-compressed textures cannot scale (%ux%u blocks to %ux%u): "
             "only what both have is copied",
             sr->width, sr->height, dr->width, dr->height);
        dr->width = sr->width = sr->width < dr->width ? sr->width : dr->width;
        dr->height = sr->height = sr->height < dr->height ? sr->height : dr->height;
    }
    if (!g_copy_blocks_seen) {
        O2N_INFO("NVN: block-compressed textures are copied in blocks (first copy: %ux%u of them, "
                 "texels a block %ux%u -> %ux%u, from %u,%u to %u,%u)",
                 sr->width, sr->height, src->bw, src->bh, dst->bw, dst->bh, sr->x, sr->y, dr->x,
                 dr->y);
        g_copy_blocks_seen = true;
    }
    wlog_tex(q, W_COPY, r->dst.tex, &r->dst.view, &r->dr);
    copy_image(q, src, dst, copy_flags(r->flags));
}

static __attribute__((noinline)) void op_copy_t2t(NvnQueueHost *q, const RecCopyT2T *r)
{
    fp_note(q, true);
    const RecTarget *s = &r->src, *d = &r->dst;
    DkImageView sv, dv;
    if (!target_view(s, &sv) || !target_view(d, &dv)) {
        ONCE("NVN: copy between textures left out: one of them is without an image");
        return;
    }
    color_seen_note(q, d->tex, &d->view);
    const bool dlss = r->mark == REC_T2T_DLSS;
    if (dlss && (g_o2n_gfx.scene_upscale || g_o2n_gfx.scene_fxaa) && dlss_upscale(q, r)) {
        wlog_tex(q, W_DLSS, d->tex, &d->view, &r->dr);
        return;
    }
    DkImageRect sr = rect(&r->sr), dr = rect(&r->dr);
    if (!copy_fit(s, &sr, d, &dr)) {
        return;
    }
    sr.z += view_slice(s);
    dr.z += view_slice(d);
    CopySide from = {.t = s, .v = &sv, .r = sr}, to = {.t = d, .v = &dv, .r = dr};
    copy_block(s, &from.bw, &from.bh);
    copy_block(d, &to.bw, &to.bh);
    const bool converts = copy_converts(r); /* logs a pair of formats once, blocks or not */
    if (from.bw * from.bh > 1 || to.bw * to.bh > 1) {
        copy_blocks(q, r, &from, &to);
        return;
    }
    const bool raw = !converts && !(r->flags & NVN_COPY_ENGINE_2D) && sr.width == dr.width &&
                     sr.height == dr.height;
    wlog_tex(q, dlss ? W_DLSS : raw ? W_COPY : W_BLIT, d->tex, &d->view, &r->dr);
    if (raw) {
        copy_image(q, &from, &to, copy_flags(r->flags));
    } else {
        blit_image(q, &from, &to, copy_flags(r->flags));
    }
}

static inline void op_copy_buf(NvnQueueHost *q, const RecCopyBuf *r)
{
    fp_note(q, true);
    if (r->size && r->size <= UINT32_MAX) {
        wlog_buf(q, W_BUF, r->dst, r->size);
        dkCmdBufCopyBuffer(q->cb, r->src, r->dst, (uint32_t)r->size);
    }
}

static __attribute__((noinline)) void op_depth_bounds(NvnQueueHost *q, const RecWords *r)
{
    const bool on = r->words[0] != 0;
    float lim[2];
    memcpy(lim, &r->words[1], sizeof(lim));
    if (on) {
        ONCE("NVN: the game uses the depth bounds test for the first time, from %d/1000 to %d/1000",
             (int)(lim[0] * 1000.0f), (int)(lim[1] * 1000.0f));
    }
    dkCmdBufSetDepthBounds(q->cb, on, lim[0], lim[1]);
    q->rs.depth.bounds = on;
}

/* NVN's patches have 1 to 32 vertices. deko3d puts the size unchecked into
   an inline method (13 bits), where a larger one would break the command
   word. */
static inline void op_patch_size(NvnQueueHost *q, const RecWords *r)
{
    uint32_t n = r->words[0];
    if (n - 1 > 31) {
        ONCE("NVN: SetPatchSize(%u): outside 1..32; clamped", n);
        n = n ? 32 : 1;
    }
    dkCmdBufSetPatchSize(q->cb, n);
}

static inline void op_poly_offset(NvnQueueHost *q, const RecWords *r)
{
    if (q->rs.unshown) {
        o2n_held_depth_bias(&q->rs.held, r->words);
        g_held_recs++;
        return;
    }
    depth_bias_send(q->cb, r->words);
}

/* Stencil value mask (0), reference (1) or write mask of the faces named;
   deko3d sets a face's three together. */
static inline void op_stencil(NvnQueueHost *q, const RecWords *r)
{
    NvnReplayState *rs = &q->rs;
    const uint32_t what = r->words[0], faces = r->words[1];
    uint8_t *field = what == 0   ? rs->depth.stencil_mask
                     : what == 1 ? rs->depth.stencil_ref
                                 : rs->depth.stencil_vmask;
    for (uint32_t f = 0; f < 2; f++) {
        if (faces >> f & 1) {
            field[f] = (uint8_t)r->words[2];
            if (!rs->unshown) {
                stencil_send(q->cb, rs, f);
            }
        }
    }
    if (rs->unshown) {
        o2n_held_stencil(&rs->held, faces);
        g_held_recs++;
    }
}

/* Counter reports: a 64-bit value and a 64-bit timestamp, 16 bytes in both
   APIs. The table is in the order of NVN's counter types. */
static __attribute__((noinline)) void op_counter(NvnQueueHost *q, const RecBuffer *r)
{
    static const uint8_t k_counter[] = {
        DkCounter_Timestamp,
        DkCounter_SamplesPassed,
        DkCounter_InputVertices,
        DkCounter_InputPrimitives,
        DkCounter_VertexShaderInvocations,
        DkCounter_TessControlShaderInvocations,
        DkCounter_TessEvaluationShaderInvocations,
        DkCounter_GeometryShaderInvocations,
        DkCounter_FragmentShaderInvocations,
        DkCounter_TessEvaluationShaderPrimitives,
        DkCounter_GeometryShaderPrimitives,
        DkCounter_ClipperInputPrimitives,
        DkCounter_ClipperOutputPrimitives,
        DkCounter_PrimitivesGenerated,
        DkCounter_TransformFeedbackPrimitivesWritten,
        DkCounter_ZcullStats,
        DkCounter_TimestampPipelineTop,
    };
    uint32_t type = r->stage;
    const bool known = type < sizeof(k_counter);
    if (r->slot == 1) { /* ResetCounter; for the timestamps deko3d resets samples passed */
        if (known) {
            dkCmdBufResetCounter(q->cb, (DkCounter)k_counter[type]);
        } else {
            ONCE("NVN: ResetCounter type %u is unknown; skipped", type);
        }
        return;
    }
    if (!known) {
        ONCE("NVN: ReportCounter: type %u is not one the runtime knows; the game gets a timestamp",
             type);
        type = 0;
    }
    wlog_buf(q, W_REPORT, r->addr, 16);
    dkCmdBufReportCounter(q->cb, (DkCounter)k_counter[type], r->addr);
    ts_note(q, r->addr, type);
}

/* deko3d's constant update takes the buffer's size in units of 256 bytes. */
static inline void op_update_ubo(NvnQueueHost *q, const RecUpdateUbo *r)
{
    const uint32_t whole = (r->ubo_size + 0xFF) & ~0xFFu;
    const bool buf_ok = r->ubo && !(r->ubo & 0xFF) && whole <= 0x10000;
    const bool part_ok = !((r->off | r->size) & 3) && r->size && r->size <= 0x7FFC &&
                         r->off + r->size <= whole;
    if (!buf_ok || !part_ok) {
        ONCE("NVN: skipped: a uniform buffer update of 0x%x bytes at offset 0x%x of the 0x%x at "
             "0x%lx, whose alignment deko3d does not take",
             r->size, r->off, r->ubo_size, LU(r->ubo));
        return;
    }
    dkCmdBufPushConstants(q->cb, r->ubo, whole, r->off, r->size, r->data);
}

/* One side of a multisample resolve; all 0 without a texture. */
typedef struct {
    Size2 size; /* at the level that is bound */
    uint32_t samples, target;
} ResolveSide;

static ResolveSide resolve_side(const RecTarget *t)
{
    const NvnTexHost *const h = nvn_tex_host(t->tex);
    ResolveSide s = {{0, 0}, h ? h->samples : 0, h ? h->target : 0};
    target_size(t, &s.size.w, &s.size.h);
    return s;
}

static __attribute__((noinline)) void op_resolve(NvnQueueHost *q, const RecResolve *r)
{
    const ResolveSide s = resolve_side(&r->src), d = resolve_side(&r->dst);
    /* deko3d resolves one 2D image into another. */
    const bool layered = nvn_tex_host(r->src.tex) &&
                         (s.target == NVN_TARGET_2D_MULTISAMPLE_ARRAY ||
                          d.target == NVN_TARGET_2D_ARRAY || d.target == NVN_TARGET_1D_ARRAY);
    const bool same = s.size.w == d.size.w && s.size.h == d.size.h;
    DkImageView from, to;
    if (s.samples <= 1 || d.samples != 1 || layered || !same || !target_view(&r->src, &from) ||
        !target_view(&r->dst, &to)) {
        ONCE("NVN: skipped: a multisample resolve that is none for deko3d: %u sample(s) %ux%u to "
             "%u sample(s) %ux%u (layered: %d)",
             s.samples, s.size.w, s.size.h, d.samples, d.size.w, d.size.h, layered);
        return;
    }
    fp_note(q, true);
    wlog_tex(q, W_RESOLVE, r->dst.tex, &r->dst.view, NULL);
    color_seen_note(q, r->dst.tex, &r->dst.view);
    dkCmdBufResolveImage(q->cb, &from, &to);
}

/* Commands with no way on the Switch 1: named once each. */
static __attribute__((noinline)) void op_unsupported(const RecWords *r)
{
    static uint32_t told;
    const uint32_t what = r->words[0] < U_COUNT ? r->words[0] : 0;
    if (!(told >> what & 1)) {
        told |= 1u << what;
        O2N_ERR("NVN: the Switch 1 has nothing for %s; the command is passed over",
                k_unsupported[what]);
    }
    g_nvn.unsupported[OP_UNSUPPORTED]++;
}

/* The colour state is one word, as in the record. */
static inline void op_color(DkCmdBuf cb, const RecWords *w)
{
    DkColorState state;
    memcpy(&state, w->words, sizeof(uint32_t));
    dkCmdBufBindColorState(cb, &state);
}

static inline void op_vattrib(NvnQueueHost *q, const RecWords *w)
{
    NvnReplayState *rs = &q->rs;
    if (!rs->unshown) {
        vattrib_bind(rs, q->cb, w->words, w->n);
        return;
    }
    o2n_held_vattrib(&rs->held, w->words, w->n); /* until a draw is done after all */
    g_held_recs++;
}

static void op_report_value(NvnQueueHost *q, const RecBuffer *r)
{
    const bool aligned = !(r->addr & 3);
    if (r->addr && aligned) {
        wlog_buf(q, W_REPORT, r->addr, 4);
        dkCmdBufReportValue(q->cb, r->slot, r->addr);
    }
}

/* The records a frame has few of, or none: a function of its own, so that the
   loop over all others stays small. */
static __attribute__((noinline)) void replay_seldom(NvnQueueHost *q, uint32_t op, const void *pl)
{
    switch (op) {
    case OP_EVENT:
        event_op(q, pl);
        break;
    case OP_COUNTER:
        op_counter(q, pl);
        break;
    case OP_REPORT_VALUE:
        op_report_value(q, pl);
        break;

    case OP_MULTI_DRAW_COUNT:
        q->rs.rt.written = 1; /* even if an error ends the draws */
        multi_draw_count(q, pl);
        break;
    case OP_DRAW_INDIRECT:
        op_draw_indirect(q, false, pl);
        break;
    case OP_DRAW_IDX_INDIRECT:
        op_draw_indirect(q, true, pl);
        break;
    case OP_DISPATCH_INDIRECT:
        op_dispatch_indirect(q, pl);
        break;

    case OP_RESOLVE:
        op_resolve(q, pl);
        break;
    case OP_COPY_B2T:
        op_copy_b2t(q, pl);
        break;
    case OP_COPY_T2B:
        op_copy_t2b(q, pl);
        break;
    case OP_COPY_T2T:
        op_copy_t2t(q, pl);
        break;
    case OP_CLEAR_TEX:
        clear_texture(q, pl);
        break;
    case OP_CLEAR_BUF:
        clear_buffer(q, pl);
        break;

    case OP_MULTISAMPLE:
        op_multisample(q, pl);
        break;
    case OP_DEPTH_BOUNDS:
        op_depth_bounds(q, pl);
        break;

    case OP_UNSUPPORTED:
        op_unsupported(pl);
        break;
    default:
        ONCE("NVN: record %u in a command buffer is none the runtime writes", op);
        break;
    }
}

/* One record. Inlined into the walk's loop (replay_list), so its prologue is
   paid once a list. What runs often is inlined here in turn, the rest is out
   of line and keeps the loop and its frame small. */
static inline __attribute__((always_inline)) void replay_rec(void *ctx, uint32_t op,
                                                             const void *pl, uint32_t size)
{
    NvnQueueHost *const q = ctx;
    if (__builtin_expect(op == OP_DEFER, 0)) {
        /* What the game bound was only known at the submit: the record as it
           is without that stands behind a head. */
        const RecDefer *const head = pl;
        pl = head + 1;
        op = head->op;
        size -= (uint32_t)sizeof(*head);
    }
    if (!rec_begin(q, op, pl, size)) {
        return;
    }
    NvnReplayState *const rs = &q->rs;
    const RecWords *const w = pl; /* for those that are a list of words */
    switch (op) {
    case OP_DRAW:
    case OP_DRAW_IDX:
        op_draw(q, op, pl);
        break;
    case OP_DISPATCH:
        op_dispatch(q, pl);
        break;

    /* What the next draw or dispatch sends. */
    case OP_PROGRAM:
        bind_program(q, pl);
        break;
    case OP_UBO:
    case OP_SSBO:
        op_buffer(rs, op, pl);
        break;
    case OP_TEXTURE:
    case OP_SEP_TEXTURE:
    case OP_SEP_SAMPLER:
    case OP_IMAGE:
        op_handle(rs, op, pl);
        break;
    case OP_TEX_POOL:
    case OP_SAMP_POOL:
        op_pool(q, op, pl);
        break;
    case OP_PUSH_CONST:
        op_push_const(q, pl);
        break;
    case OP_UPDATE_UBO:
        op_update_ubo(q, pl);
        break;

    /* Vertices. */
    case OP_VBUF:
        op_vbuf(q, pl);
        break;
    case OP_VATTRIB:
        op_vattrib(q, w);
        break;
    case OP_VSTREAM:
        op_vstream(q, w);
        break;
    case OP_PATCH_SIZE:
        op_patch_size(q, w);
        break;
    case OP_PRIM_RESTART:
        dkCmdBufSetPrimitiveRestart(q->cb, w->words[0] != 0, w->words[1]);
        break;

    /* From the rasterizer on. */
    case OP_VIEWPORTS:
        op_viewports(q, pl);
        break;
    case OP_SCISSORS:
        op_scissors(q, pl);
        break;
    case OP_DEPTH_RANGES:
        op_depth_ranges(q, pl);
        break;
    case OP_POLYGON:
        op_polygon(q, w);
        break;
    case OP_POLY_OFFSET:
        op_poly_offset(q, w);
        break;
    case OP_RAST_DISCARD:
        rs->rast.discard = w->words[0] != 0;
        rast_bind(q->cb, rs);
        break;
    case OP_DEPTH_STENCIL:
        op_depth_stencil(q, w);
        break;
    case OP_STENCIL:
        op_stencil(q, w);
        break;
    case OP_BLEND:
        op_blend(q, w);
        break;
    case OP_COLOR:
        op_color(q->cb, w);
        break;
    case OP_CHMASK:
        op_chmask(q, w);
        break;
    case OP_STATE:
        state_op(q, w);
        break;

    /* Passes, and what lies between them. */
    case OP_RENDER_TARGETS:
        op_targets(q, pl);
        break;
    case OP_CLEAR_COLOR:
        op_clear_color(q, pl);
        break;
    case OP_CLEAR_DS:
        op_clear_ds(q, pl);
        break;
    case OP_COPY_BUF:
        op_copy_buf(q, pl);
        break;
    case OP_BARRIER:
        barrier(q, w->words[0]);
        fp_count(q, true, w->words[0]);
        break;
    case OP_FENCE:
        op_fence(q, w);
        break;
    case OP_WAIT:
        op_wait(q, w);
        break;

    default:
        replay_seldom(q, op, pl);
        break;
    }
}

/* How the walk reads the records. Much of a game's command memory is
   uncached for the CPU (its pools also hold GPU data and are GPU memory
   blocks), so every load of a record goes to memory, and the next record
   cannot be found before this one's size is in. Copying a stretch first
   replaces those by loads that need not wait for each other, and the records
   then come from the CPU's cache (o2n_nvn_cmd_walk_win_inline). Where the
   command memory is cached that copy is only extra work. Which way wins
   depends on the scene, so the replay measures. A trial of RW_TRIAL frames
   plays each pair of frames once each way, the order in a pair picked by a
   hash of its number (work a game does every other frame then favours
   neither way). The faster way holds for RW_HOLD frames, or until the
   records of RW_WATCH frames have more than doubled or halved against the
   trial's: another scene. Service thread only. */
#define REPLAY_WIN 8192u /* bytes copied at a time */
/* In frames: */
#define RW_WATCH 64u
#define RW_TRIAL 128u
#define RW_HOLD 2048u
#define RW_WATCH_MIN 500u /* records a frame; with fewer both times no new trial */
_Static_assert(REPLAY_WIN % 8 == 0, "a list walks through this window in words of 8 bytes");
static uint8_t g_replay_win[REPLAY_WIN] __attribute__((aligned(64)));
static bool g_replaying;
enum { RW_IN_PLACE, RW_COPIED };
static struct {
    struct {
        uint64_t ticks, recs;
    } way[2];               /* the running trial, by way */
    uint8_t now, best;      /* this submit's way; the last trial's winner */
    uint32_t frame;         /* g_shown_gen at the last submit */
    uint32_t trial;         /* frames the trial still takes, 0 in a hold */
    uint32_t hold;          /* frames the hold still takes */
    uint32_t trials, copied_won, ended_early;
    uint64_t trial_recs;    /* the last trial's records per RW_WATCH frames; 0: no trial yet */
    uint64_t watch_recs;    /* the hold's records since they were last compared, */
    uint32_t watch_frames;  /* and frames */
} g_rw = {.best = RW_COPIED, .trial = RW_TRIAL};

/* 19.2 MHz ticks for n records as ns a record. */
static unsigned long rw_ns(uint64_t ticks, uint64_t n)
{
    return (unsigned long)(ticks * 625 / 12 / n);
}

/* The trial's last frame is over. */
static void rw_trial_end(void)
{
    const uint64_t rc = g_rw.way[RW_COPIED].recs, tc = g_rw.way[RW_COPIED].ticks;
    const uint64_t rp = g_rw.way[RW_IN_PLACE].recs, tp = g_rw.way[RW_IN_PLACE].ticks;
    g_rw.hold = RW_TRIAL; /* one way had no submits: the next trial comes soon */
    if (rc && rp) {
        const bool copied = tc * rp <= tp * rc;
        g_rw.best = copied ? RW_COPIED : RW_IN_PLACE;
        g_rw.hold = RW_HOLD;
        g_rw.trials++;
        g_rw.copied_won += copied;
        g_rw.trial_recs = (rc + rp) * RW_WATCH / RW_TRIAL;
        if (g_rw.trials <= 4 || g_rw.trials % 16 == 0) {
            O2N_INFO_LONG("NVN: replay reads, trial %u (%u frames each way, %lu records a frame): "
                          "%lu ns a record if copied first, %lu ns in place. For up to %u frames: "
                          "%s (%u of %u trials were for copying first; %u holds ended early, as "
                          "the records a frame changed)",
                          g_rw.trials, RW_TRIAL / 2, LU((rc + rp) / RW_TRIAL), rw_ns(tc, rc),
                          rw_ns(tp, rp), RW_HOLD, copied ? "copied first" : "in place",
                          g_rw.copied_won, g_rw.trials, g_rw.ended_early);
        }
    }
    memset(g_rw.way, 0, sizeof(g_rw.way));
    g_rw.watch_recs = 0;
    g_rw.watch_frames = 0;
}

/* One more frame of a hold: true when the scene has changed so much since
   the trial that its answer may be another. */
static bool rw_scene_changed(void)
{
    if (++g_rw.watch_frames < RW_WATCH) {
        return false;
    }
    const uint64_t now = g_rw.watch_recs, then = g_rw.trial_recs;
    g_rw.watch_recs = 0;
    g_rw.watch_frames = 0;
    const uint64_t most = now > then ? now : then;
    if (!then || most < (uint64_t)RW_WATCH * RW_WATCH_MIN ||
        (now <= 2 * then && then <= 2 * now)) {
        return false;
    }
    g_rw.ended_early++;
    return true;
}

/* A submit begins: the way its lists are read. */
static void rw_begin(void)
{
    if (g_rw.frame != g_shown_gen) {
        g_rw.frame = g_shown_gen;
        if (g_rw.trial) {
            if (--g_rw.trial == 0) {
                rw_trial_end();
            }
        } else {
            if (g_rw.hold) {
                g_rw.hold--;
            }
            if (!g_rw.hold || rw_scene_changed()) {
                g_rw.trial = RW_TRIAL;
            }
        }
    }
    if (!g_rw.trial) {
        g_rw.now = g_rw.best;
        return;
    }
    /* The pair's number through a 32-bit mixer (lowbias32), its top bit. */
    uint32_t h = g_rw.frame >> 1;
    h = (h ^ h >> 16) * 0x7feb352du;
    h = (h ^ h >> 15) * 0x846ca68bu;
    g_rw.now = (uint8_t)((g_rw.frame & 1) ^ h >> 31);
}

/* A submit's replay took this long for this many records. */
static void rw_end(uint64_t ticks, uint64_t recs)
{
    if (g_rw.trial) {
        g_rw.way[g_rw.now].ticks += ticks;
        g_rw.way[g_rw.now].recs += recs;
    } else {
        g_rw.watch_recs += recs;
    }
}

/* The queue's render condition, if it has one now: set for a list, or ended. */
static inline void list_condition(NvnQueueHost *q, bool on)
{
    if (q->rs.cond.mode) {
        o2nCmdBufSetRenderCondition(q->cb, on ? q->rs.cond.addr : 0, on ? q->rs.cond.mode : 1);
    }
}

/* Replays one command list of the game. Its render condition ends with it:
   what the runtime itself draws on the queue between lists (presenting)
   always draws. */
static __attribute__((noinline)) void replay_list(NvnQueueHost *q, uint64_t handle,
                                                  O2nNvnWalk *w)
{
    list_condition(q, true);
    if (!g_replaying) {
        g_replaying = true;
        o2n_nvn_cmd_walk_win_inline(handle, replay_rec, q,
                                    g_rw.now == RW_COPIED ? g_replay_win : NULL, REPLAY_WIN,
                                    &g_rec_delta, w);
        g_replaying = false;
    } else {
        /* Cannot happen: lists are replayed by submits alone, no record
           starts one, and a split serves only calls that replay nothing. A
           walk that allowed it would hold every record handler twice. */
        ONCE("NVN: queue %u: a list calls one from inside a replay, which is not followed",
             (unsigned)(q - g_nvn.queues) + 1);
        *w = (O2nNvnWalk){.bad = 3, .bad_at = handle};
    }
    list_condition(q, false);
}

/* From the reports below: GPU timestamps and the present. */
static void fp_present(uint32_t qslot);
enum { DS_START, DS_MID, DS_END }; /* a mark for draw_timing: where in a submit */
static void ds_mark(NvnQueueHost *q, uint16_t ent, int kind);
static bool fp_mark(NvnQueueHost *q, uint32_t kind);
/* For the present being run: the present gate group it ends (taken by nvn.c
   nvnQueuePresentTexture when the game presents), or the refreshes a frame of
   several steps is held for (frame_steps). */
static uint32_t g_present_group, g_present_steps;

/* What this submit's records are replayed with: nothing is taken as known of
   the state sent before it. */
static void submit_begin(NvnQueueHost *q, uint32_t flags)
{
    NvnReplayState *rs = &q->rs;
    rs->unshown = (flags & NVN_SUBMIT_UNSHOWN) != 0;
    rs->pgate = nvn_pgate_on();
    g_pg_unshown += rs->unshown;
    o2n_nvn_nocpu_sweep();
    /* These two settings count as they are now for the whole submit. */
    const bool info = o2n_log_get_level() >= O2N_LOG_INFO;
    rx_set(RX_FR, info);
    rx_set(RX_DIAG, g_o2n_gfx.diagnostics);
    ring_begin(q);
    rs->vtx.nattr_sent = NVN_VTX_UNSENT;
    rs->vtx.nstream_sent = NVN_VTX_UNSENT;
    rs->own.support_sent = 0;
    cs_submit_edge();
}

/* Replays command list `handle` on q. */
static void submit_list(NvnQueueHost *q, uint64_t handle)
{
    O2nNvnWalk w;
    replay_list(q, handle, &w);
    if (!w.bad) {
        return;
    }
    /* 1: neither a piece nor a link, but a control word that the walk could
       read; it is printed. */
    const uint64_t word = w.bad == 1 ? *(const uint64_t *)(uintptr_t)w.bad_at : 0;
    O2N_ERR("NVN: a broken list (%d) in command buffer 0x%lx, after %u records: at 0x%lx, word "
            "0x%lx",
            w.bad, LU(handle), w.records, LU(w.bad_at), LU(word));
}

/* A game submit: its n command lists as deko3d commands on the queue, handed
   to the GPU in one list or several (list_split). */
static uint32_t submit(uint32_t slot, uint32_t n, const uint64_t *handles, uint32_t flags)
{
    NvnQueueHost *const q = &g_nvn.queues[slot - 1];
    if (!q->q) {
        return k_fail;
    }
    submit_begin(q, flags);
    const bool timed = fp_mark(q, O2N_PT_SUBMIT_START);
    ds_mark(q, O2N_DT_NONE, DS_START);
    rw_begin();
    const uint64_t before = q->records, start = armGetSystemTick();
    SubmitSplit *const split = &g_split[slot - 1];
    split->t0 = start;
    split->n = 0;
    split->on = !g_split_off;
    split->timed = timed;
    for (const uint64_t *h = handles, *const end = handles + n; h < end; h++) {
        submit_list(q, *h);
    }
    if (q->rs.held.held) {
        held_send(q);
    }
    split->on = false;
    const uint64_t ticks = armGetSystemTick() - start, records = q->records - before;
    rw_end(ticks, records);
    ReplaySum *const sum = &g_rp[q->rs.unshown != 0];
    sum->n++;
    sum->ticks += ticks;
    sum->recs += records;
    if (split->timed) {
        (void)fp_mark(q, O2N_PT_SUBMIT_END);
    }
    ds_mark(q, O2N_DT_NONE, DS_END);
    cs_submit_edge();
    q->rs.unshown = 0; /* the submit's marks still say what it was */
    ring_submit(q);
    const uint64_t nth = q->submits;
    if (nth == 3 || !(nth & (nth - 1))) {
        O2N_INFO("NVN: queue %u has had %lu submit(s): %lu draws in %lu records, %lu more left out "
                 "as they have no shader; deko3d errors: %u",
                 slot, LU(nth), LU(q->draws), LU(q->records), LU(q->skipped_draws), g_dk_errors);
    }
    return 0;
}

/* --- windows -------------------------------------------------------------------------
 *
 * A window's swapchain. With docked_output = 1080 its images have the docked
 * size, and a crop shows their top-left 1280x720 while the game last read
 * handheld as the console mode; with 720 they are 1280x720 and need none. */

static bool docked(void)
{
    return o2n_ipc_operation_mode() == 1;
}

/* Brings the picture's size (w->width, w->height: what a present fills) in
   line with the console mode. The swapchain's crop is in the image's memory
   coordinates, as the 2D engine's copy is (deko3d's origin mode concerns
   rasterizing only), so both name the same part of memory; with a lower-left
   origin deko3d flips the window vertically, that part included. */
static void output_follow(NvnWinHost *w, bool first)
{
    if (w->img_w == SC_WIDTH && w->img_h == SC_HEIGHT) {
        return; /* no room for another size */
    }
    const bool big = docked();
    const uint32_t width = big ? w->img_w : SC_WIDTH, height = big ? w->img_h : SC_HEIGHT;
    if (first || w->width != width || w->height != height) {
        static uint32_t told;
        dkSwapchainSetCrop(w->sc, 0, 0, (int32_t)width, (int32_t)height);
        w->width = width;
        w->height = height;
        if (told++ < 16) {
            O2N_INFO("NVN: from present %lu on the picture has %ux%u (%s), cut out of images of "
                     "%ux%u",
                     (unsigned long)w->presents + 1, width, height, big ? "docked" : "handheld",
                     w->img_w, w->img_h);
        }
    }
}

/* A swapchain of the first n images, NULL when it is refused. deko3d tells
   of a refusal (nwindowSetDimensions, nwindowConfigureBuffer) with
   diagAbortWithResult and not with NULL, so the try has a guard of its own:
   the one around the service call would fail the window before fewer images
   were tried. deko3d takes the half-made swapchain down first, which gives
   the window's buffers back, so another try can follow. */
static DkSwapchain swapchain_try(void *nwin, const DkImage *const *images, uint32_t n)
{
    DkSwapchainMaker maker;
    dkSwapchainMakerDefaults(&maker, g_nvn.dev, nwin, images, n);
    NvnGuard g;
    if (GUARD_TRY(&g)) {
        guard_log("dkSwapchainCreate");
        return NULL;
    }
    DkSwapchain made = dkSwapchainCreate(&maker);
    GUARD_END(&g);
    return made;
}

/* The layout of a 2D image of RGBA8 texels. pitch: the bytes of a row if the
   image is pitch-linear, else 0. */
static void rgba_layout(DkImageLayout *layout, uint32_t flags, uint32_t w, uint32_t h,
                        uint32_t pitch)
{
    DkImageLayoutMaker maker;
    dkImageLayoutMakerDefaults(&maker, g_nvn.dev);
    maker.format = DkImageFormat_RGBA8_Unorm;
    maker.dimensions[1] = h;
    maker.dimensions[0] = w;
    maker.flags = flags;
    if (pitch) {
        maker.pitchStride = pitch;
    }
    dkImageLayoutInitialize(layout, &maker);
}

/* The block and images of a swapchain for window w: `room` of them, their
   addresses in list. False: no memory. */
static bool win_images_make(NvnWinHost *w, uint32_t room, const DkImage *list[NVN_SC_IMAGES_MAX])
{
    DkImageLayout layout;
    rgba_layout(&layout,
                DkImageFlags_Usage2DEngine | DkImageFlags_UsagePresent | DkImageFlags_UsageRender,
                w->img_w, w->img_h, 0);
    const uint32_t align = dkImageLayoutGetAlignment(&layout);
    const uint32_t each = ((uint32_t)dkImageLayoutGetSize(&layout) + align - 1) & ~(align - 1);
    const DkMemBlockMaker block =
        block_maker(room * each, DkMemBlockFlags_Image | DkMemBlockFlags_GpuCached);
    w->mem = memblock_create(&block);
    for (uint32_t i = 0; w->mem && i < room; i++) {
        dkImageInitialize(&w->images[i], &layout, w->mem, i * each);
        list[i] = &w->images[i];
    }
    return w->mem != NULL;
}

/* A swapchain with w->nimg of the images, or with fewer when the system
   refuses that: first the game's own number (asked), then 2. w->nimg tells
   what it became. */
static DkSwapchain win_swapchain(NvnWinHost *w, void *nwin, const DkImage *const *list,
                                 uint32_t asked)
{
    bool option = w->nimg != asked; /* gpu_swapchain_images named the number */
    for (;;) {
        const DkSwapchain made = swapchain_try(nwin, list, w->nimg);
        const uint32_t next = option ? asked : 2;
        if (made || (!option && w->nimg <= 2)) {
            return made;
        }
        O2N_ERR("NVN: %sno swapchain with %u images; next try: %u",
                option ? "gpu_swapchain_images: " : "", w->nimg, next);
        w->nimg = next;
        option = false;
    }
}

/* The swapchain of window slot: 0, or k_fail. */
static uint32_t win_init(uint32_t slot)
{
    if (make_device(g_nvn.origin, g_nvn.depth)) {
        return k_fail;
    }
    NvnWinHost *const w = &g_nvn.wins[slot - 1];
    void *const nwin = o2n_gfx_take_window();
    if (!nwin) {
        O2N_ERR("NVN: the launcher has no window to give the game's swapchain");
        return k_fail;
    }
    const bool full = g_o2n_gfx.docked_output != 720;
    w->img_w = full ? O2N_OUTPUT_DOCKED_WIDTH : SC_WIDTH;
    w->img_h = full ? O2N_OUTPUT_DOCKED_HEIGHT : SC_HEIGHT;

    /* The game's own number of window textures, 2 or 3, unless
       gpu_swapchain_images names another. The memory has room for the game's
       number as well, for when the system refuses the other one. */
    const uint32_t asked = w->ntex <= 2 ? 2 : 3;
    const DkImage *list[NVN_SC_IMAGES_MAX];
    w->nimg = g_sc_images ? g_sc_images : asked;
    if (!win_images_make(w, w->nimg > asked ? w->nimg : asked, list)) {
        O2N_ERR("NVN: there is no memory for the swapchain's images");
        return k_fail;
    }
    w->sc = win_swapchain(w, nwin, list, asked);
    if (!w->sc) {
        block_free(&w->mem);
        O2N_ERR("NVN: deko3d made no swapchain, so the window stays without one");
        return k_fail;
    }
    w->sc_interval = w->interval > 0 ? w->interval : 1;
    dkSwapchainSetSwapInterval(w->sc, (uint32_t)w->sc_interval);
    /* Nothing is shown yet. */
    memset(w->shown_crop, 0, sizeof(w->shown_crop));
    w->shown_interval = w->interval;
    w->width = SC_WIDTH;
    w->height = SC_HEIGHT;
    O2N_INFO("NVN: window %u has a swapchain of %u images of %ux%u (the docked output's size) for "
             "the game's %d texture(s), at interval %d",
             slot, w->nimg, w->img_w, w->img_h, w->ntex, w->interval);
    output_follow(w, true);
    return 0;
}

static uint32_t win_fini(uint32_t slot)
{
    NvnWinHost *const w = &g_nvn.wins[slot - 1];
    /* Any queue may still draw into the images. */
    for (NvnQueueHost *q = g_nvn.queues; q < g_nvn.queues + NVN_MAX_QUEUES; q++) {
        if (q->q) {
            dkQueueWaitIdle(q->q);
        }
    }
    if (w->sc) {
        dkSwapchainDestroy(w->sc);
    }
    if (w->mem) {
        dkMemBlockDestroy(w->mem);
    }
    w->sc = NULL;
    w->mem = NULL;
    O2N_INFO("NVN: window %u is closed; it had %lu presents", slot, LU(w->presents));
    __atomic_store_n(&w->used, 0, __ATOMIC_RELEASE); /* the slot is free */
    return 0;
}

/* --- present probe: what the screen shows -------------------------------------------
 *
 * Tells a game that draws black from a copy that fails: some presents copy a
 * few texels to blocks the CPU reads, and a later present logs them once the
 * GPU is past them. In g_probe: five points and one texel of the status strip
 * from the swapchain image, as it goes to the display (RGBA8), then the
 * centre texel of the game's window texture (its raw bytes). In g_probe_grid:
 * a grid of the window texture's texels, since a loading screen can be black
 * but for a small icon. A texel that still has the filling was not copied. */
#define PROBE_POINTS 5u
enum { PROBE_STRIP = PROBE_POINTS, PROBE_TEX, PROBE_COPIES };
#define PROBE_STRIDE 0x100u /* one copy destination each */
#define PROBE_BLOCK 0x1000u
_Static_assert(PROBE_COPIES * PROBE_STRIDE <= PROBE_BLOCK, "probe block");
enum { GRID_W = 32, GRID_H = 18, GRID_STRIDE = 16 }; /* texels, and bytes for each */
#define GRID_SIZE ((GRID_W * GRID_H * GRID_STRIDE + 0xFFFu) & ~0xFFFu)
#define PROBE_FILL 0xEE
static DkMemBlock g_probe, g_probe_grid;
static DkFence g_probe_fence;
static bool g_probe_armed, g_probe_grid_armed, g_probe_failed;
/* Of the armed probe: */
static uint32_t g_probe_tslot, g_probe_format;
static uint64_t g_probe_present;

static bool pass_frame(uint64_t after_present);

/* The first presents, one a second in, then one about every 10 s; and those
   of the frames with pass summaries. */
static bool probe_due(uint64_t n)
{
    return n <= 3 || n == 60 || n % 600 == 0 || pass_frame(n - 1);
}

/* The first three bytes of a texel, added up: R, G and B of RGBA8. */
static uint32_t texel_sum(uint32_t v)
{
    return (v & 0xFF) + (v >> 8 & 0xFF) + (v >> 16 & 0xFF);
}

static void probe_grid_log(void)
{
    const volatile uint32_t *g = dkMemBlockGetCpuAddr(g_probe_grid);
    uint32_t lit = 0, missing = 0, best = 0;
    uint32_t left = GRID_W, right = 0, upper = GRID_H, lower = 0;
    for (uint32_t i = 0; i < GRID_W * GRID_H; i++, g += GRID_STRIDE / sizeof(*g)) {
        const uint32_t v = *g, x = i % GRID_W, y = i / GRID_W;
        if (v == PROBE_FILL * 0x01010101u) {
            missing++;
        } else if (texel_sum(v)) {
            lit++;
            left = x < left ? x : left;
            right = x > right ? x : right;
            upper = y < upper ? y : upper;
            lower = y; /* rows only go up */
            best = texel_sum(v) > texel_sum(best) ? v : best;
        }
    }
    if (!lit) {
        O2N_INFO("NVN: present %lu: the game picture is black at all %u grid samples%s",
                 (unsigned long)g_probe_present, GRID_W * GRID_H - missing,
                 missing ? " (the rest were not copied)" : "");
        return;
    }
    O2N_INFO("NVN: present %lu: the game picture has %u of %u grid samples not black (columns "
             "%u-%u, rows %u-%u of %ux%u; brightest %08x)%s",
             (unsigned long)g_probe_present, lit, GRID_W * GRID_H, left, right, upper, lower,
             GRID_W, GRID_H, best, missing ? "; some samples not copied" : "");
}

/* Word i of what the probe copied to its place `spot`. */
static uint32_t probe_word(const volatile uint8_t *block, uint32_t spot, uint32_t i)
{
    return ((const volatile uint32_t *)(const volatile void *)&block[PROBE_STRIDE * spot])[i];
}

/* Logs an earlier present's probe once the GPU has written it. */
static void probe_read(void)
{
    if (!g_probe_armed || dkFenceWait(&g_probe_fence, 0) != DkResult_Success) {
        return;
    }
    const volatile uint8_t *const b = dkMemBlockGetCpuAddr(g_probe);
    _Static_assert(PROBE_POINTS == 5, "the centre and four points");
    O2N_INFO_LONG("NVN: present %lu on the screen, as 0xAABBGGRR: %08x in the centre, %08x %08x "
                  "%08x %08x at the quarter points, %08x in the status strip. The game's texture "
                  "(slot %u, format 0x%x) has %08x %08x in its centre",
                  LU(g_probe_present), probe_word(b, 0, 0), probe_word(b, 1, 0),
                  probe_word(b, 2, 0), probe_word(b, 3, 0), probe_word(b, 4, 0),
                  probe_word(b, PROBE_STRIP, 0), g_probe_tslot, g_probe_format,
                  /* its bytes in the order of memory */
                  __builtin_bswap32(probe_word(b, PROBE_TEX, 0)),
                  __builtin_bswap32(probe_word(b, PROBE_TEX, 1)));
    if (g_probe_grid_armed) {
        probe_grid_log();
    }
    g_probe_armed = g_probe_grid_armed = false;
}

static void texel_copy(DkCmdBuf cb, const DkImageView *v, uint32_t x, uint32_t y, DkGpuAddr to)
{
    const DkImageRect r = {x, y, 0, 1, 1, 1};
    const DkCopyBuf d = {to, 0, 0};
    dkCmdBufCopyImageToBuffer(cb, v, &r, &d, 0);
}

/* A block for the CPU to read copies from (CPU uncached, GPU cached). */
static DkMemBlock probe_block(uint32_t size)
{
    DkMemBlockMaker mm;
    dkMemBlockMakerDefaults(&mm, g_nvn.dev, size);
    return memblock_create(&mm);
}

/* The copies from the picture on the screen: the points, in quarters of its
   size, and one from the status strip. */
static void probe_screen(DkCmdBuf cb, const DkImageView *screen, uint32_t w, uint32_t h,
                         uint32_t strip_y, DkGpuAddr to)
{
    static const uint8_t k_quarters[PROBE_POINTS][2] = {
        {2, 2}, /* the centre */
        {1, 1}, {3, 1}, {1, 3}, {3, 3},
    };
    for (uint32_t i = 0; i < PROBE_POINTS; i++) {
        texel_copy(cb, screen, k_quarters[i][0] * w / 4, k_quarters[i][1] * h / 4,
                   to + i * PROBE_STRIDE);
    }
    texel_copy(cb, screen, 4, strip_y < h ? strip_y : h - 1, to + PROBE_STRIP * PROBE_STRIDE);
}

/* The copies from the game's window texture: its centre, and the middles of
   the grid's cells if the grid has memory. */
static void probe_texture(DkCmdBuf cb, const NvnTexHost *t, DkGpuAddr to)
{
    DkImageView v;
    dkImageViewDefaults(&v, &t->img);
    texel_copy(cb, &v, t->width / 2, t->height / 2, to + PROBE_TEX * PROBE_STRIDE);
    g_probe_grid = g_probe_grid ? g_probe_grid : probe_block(GRID_SIZE);
    if (!g_probe_grid) {
        return;
    }
    memset(dkMemBlockGetCpuAddr(g_probe_grid), PROBE_FILL, GRID_SIZE);
    DkGpuAddr cell = dkMemBlockGetGpuAddr(g_probe_grid);
    for (uint32_t row = 0; row < GRID_H; row++) {
        for (uint32_t col = 0; col < GRID_W; col++, cell += GRID_STRIDE) {
            texel_copy(cb, &v, (2 * col + 1) * t->width / (2 * GRID_W),
                       (2 * row + 1) * t->height / (2 * GRID_H), cell);
        }
    }
    g_probe_grid_armed = true;
}

/* The probe of present n, in q's commands after the picture's copy. strip_y:
   a row of the status strip, whose texel has the strip's background once its
   copy landed (without a strip it has the game's picture). t: the window
   texture, NULL when it has no image. */
static void probe_record(NvnQueueHost *q, const DkImageView *screen, uint32_t w, uint32_t h,
                         uint32_t strip_y, const NvnTexHost *t, uint32_t tslot, uint64_t n)
{
    if (g_probe_failed || g_probe_armed || !probe_due(n)) {
        return;
    }
    g_probe = g_probe ? g_probe : probe_block(PROBE_BLOCK);
    if (!g_probe) {
        g_probe_failed = true;
        ONCE("NVN: present probe is off: it got no memory");
        return;
    }
    memset(dkMemBlockGetCpuAddr(g_probe), PROBE_FILL, PROBE_COPIES * PROBE_STRIDE);
    const DkGpuAddr to = dkMemBlockGetGpuAddr(g_probe);
    dkCmdBufBarrier(q->cb, DkBarrier_Full, 0); /* the picture's copy comes first */
    probe_screen(q->cb, screen, w, h, strip_y, to);
    if (t && t->ok && t->width && t->height) {
        probe_texture(q->cb, t, to);
    }
    dkCmdBufSignalFence(q->cb, &g_probe_fence, true);
    g_probe_tslot = tslot;
    g_probe_format = t ? t->format : 0;
    g_probe_present = n;
    g_probe_armed = true;
}

/* --- screen dump (diagnostic) ----------------------------------------------------
 *
 * Saves the window texture of a present as screen-<k>.bmp, next to the logs.
 * The file has three panes under each other, SHOT_W x SHOT_PANE each: the
 * whole picture made smaller, then a cut at full size from the area where
 * menus usually are (starting at 1/5 of the width, 1/4 of the height), then
 * the top-left corner at full size. The 2D engine fills a pitch-linear image
 * with them, from which the CPU makes a 24-bit BMP. When: present 600 gives
 * file 1; 301, 1201 and 2401 presents after the first image registration give
 * 2, 3 and 4 (the frame capture and the readback use the same frames); files
 * from 5 on come with the periodic diagnostic frames (diag_index). The log
 * says which cuts were made, and what crop the window has. */
#define SHOT_PANES 3u
#define SHOT_PANE 360u
#define SHOT_W 640u
#define SHOT_H (SHOT_PANES * SHOT_PANE)
#define SHOT_ROW (SHOT_W * 3u) /* a row in the file; a multiple of 4, as BMP wants */
_Static_assert(SHOT_ROW % 4 == 0, "BMP rows");
#define LE16(v) (v) & 0xFF, (v) >> 8 & 0xFF
#define LE32(v) LE16(v), LE16((v) >> 16)
#define SHOT_HDR 54u
#define SHOT_FILE (SHOT_HDR + SHOT_ROW * SHOT_H)
/* The file's head, the same for each: a BITMAPFILEHEADER and a
   BITMAPINFOHEADER (40 bytes). */
static const uint8_t k_shot_hdr[SHOT_HDR] = {
    'B', 'M', LE32(SHOT_FILE), LE32(0), LE32(SHOT_HDR), /* where the pixels start */
    LE32(40), LE32(SHOT_W), LE32(SHOT_H), LE16(1), LE16(24), /* planes, bits a pixel */
    LE32(0), LE32(SHOT_ROW * SHOT_H), /* not packed; the pixels' bytes */
};
#undef LE16
#undef LE32
static struct {
    /* The picture, */
    DkImage img;
    DkMemBlock mem;
    DkFence fence;
    bool made, failed;
    /* and what is in it from being armed to the file's end: */
    bool armed;
    uint32_t file, tslot, tw, th;
    uint64_t present;
    int32_t crop[4];
    DkImageRect pane[SHOT_PANES]; /* what each pane shows of the texture */
} g_shot;
/* The file is written by the launcher main thread (o2n/diagfile.h), which
   reads g_shot.mem as it goes: nothing new is copied there while it is busy. */
static size_t shot_fill(O2nDiagFile *d, uint64_t at, uint8_t *buf, size_t max);
static void shot_done(O2nDiagFile *d, bool ok);
static O2nDiagFile g_shot_df = {.size = SHOT_FILE, .fill = shot_fill, .done = shot_done};
static uint8_t g_shot_line[SHOT_ROW];
static const volatile uint32_t *g_shot_cpu;

/* The file present n goes to, counted from 0; -1: none. */
static int shot_due(uint64_t n)
{
    if (g_o2n_gfx.diagnostics && n == 600) {
        return 0;
    }
    if (!g_o2n_gfx.diagnostics || !g_pass_first || n < g_pass_first) {
        return -1;
    }
    switch (n - g_pass_first) {
    case 301:
        return 1;
    case 1201:
        return 2;
    case 2401:
        return 3;
    default: {
        const uint32_t k = diag_index(n - 1);
        return k ? 3 + (int)k : -1;
    }
    }
}

/* Up to max bytes of the file from byte at on: the header, then the rows
   from the bottom up as B, G, R. Runs on the launcher main thread. */
static size_t shot_fill(O2nDiagFile *d, uint64_t at, uint8_t *buf, size_t max)
{
    (void)d;
    if (at < sizeof(k_shot_hdr)) {
        const size_t left = sizeof(k_shot_hdr) - (size_t)at, n = left < max ? left : max;
        memcpy(buf, k_shot_hdr + at, n);
        return n;
    }
    at -= sizeof(k_shot_hdr);
    size_t done = 0;
    while (done < max && at < (uint64_t)SHOT_ROW * SHOT_H) {
        const uint32_t row = (uint32_t)(at / SHOT_ROW), skip = (uint32_t)(at % SHOT_ROW);
        size_t n = SHOT_ROW - skip;
        n = n < max - done ? n : max - done;
        /* A whole row goes straight into buf, a part of one by way of
           g_shot_line. */
        uint8_t *out = n == SHOT_ROW ? buf + done : g_shot_line;
        const volatile uint32_t *px = g_shot_cpu + (size_t)(SHOT_H - 1 - row) * SHOT_W;
        for (uint32_t x = 0; x < SHOT_W; x++) {
            const uint32_t v = px[x];
            out[3 * x + 0] = (uint8_t)(v >> 16);
            out[3 * x + 1] = (uint8_t)(v >> 8);
            out[3 * x + 2] = (uint8_t)v;
        }
        if (out == g_shot_line) {
            memcpy(buf + done, g_shot_line + skip, n);
        }
        done += n;
        at += n;
    }
    return done;
}

static void shot_done(O2nDiagFile *d, bool ok)
{
    (void)d;
    const DkImageRect *const mid = &g_shot.pane[1], *const corner = &g_shot.pane[2];
    const int32_t *const crop = g_shot.crop;
    O2N_INFO("NVN: screen-%u.bmp %s: present %lu from window texture slot %u (%ux%u, cropped by "
             "the window to %d,%d %dx%d) in %ux%u: scaled, then 1:1 from %u,%u and from %u,%u",
             g_shot.file + 1, ok ? "is written" : "could not be written", LU(g_shot.present),
             g_shot.tslot, g_shot.tw, g_shot.th, crop[0], crop[1], crop[2], crop[3], SHOT_W,
             SHOT_H, mid->x, mid->y, corner->x, corner->y);
}

/* Hands the file over once the GPU has made the picture. */
static void shot_write(void)
{
    const bool made = g_shot.armed && dkFenceWait(&g_shot.fence, 0) == DkResult_Success;
    if (!made) {
        return;
    }
    char *const path = g_shot_df.path;
    g_shot_cpu = dkMemBlockGetCpuAddr(g_shot.mem);
    g_shot.armed = false;
    o2n_snprintf(path, sizeof(g_shot_df.path), "%s/screen-%u.bmp", o2n_log_dir(), g_shot.file + 1);
    if (!o2n_diagfile_post(&g_shot_df)) {
        O2N_ERR("NVN: screen dump: no %s this time, as too many diagnostic files wait to be "
                "written", path);
    }
}

/* The image the panes are copied into. */
static bool shot_make(void)
{
    DkImageLayout layout;
    rgba_layout(&layout, DkImageFlags_Usage2DEngine | DkImageFlags_PitchLinear, SHOT_W, SHOT_H,
                SHOT_W * 4u);
    const DkMemBlockMaker block = block_maker(
        (uint32_t)dkImageLayoutGetSize(&layout),
        DkMemBlockFlags_Image | DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    g_shot.mem = memblock_create(&block);
    if (g_shot.mem) {
        dkImageInitialize(&g_shot.img, &layout, g_shot.mem, 0);
    }
    return g_shot.mem != NULL;
}

/* The start of a crop of n texels that wants to begin at `at` of `size`. */
static uint32_t crop_start(uint32_t at, uint32_t n, uint32_t size)
{
    return at + n <= size ? at : size - n;
}

/* Has the dump its image? Asked for once a run. */
static bool shot_ready(void)
{
    if (!g_shot.made) {
        g_shot.made = true;
        g_shot.failed = !shot_make();
        if (g_shot.failed) {
            ONCE("NVN: screen dump is off: it got no memory");
        }
    }
    return !g_shot.failed;
}

/* The panes of texture t: all of it scaled, then two cuts 1:1, from its
   middle and from its corner. */
static void shot_copy(DkCmdBuf cb, const NvnTexHost *t)
{
    const uint32_t cw = t->width < SHOT_W ? t->width : SHOT_W;
    const uint32_t ch = t->height < SHOT_PANE ? t->height : SHOT_PANE;
    const struct {
        DkImageRect from;
        uint32_t w, h, flags;
    } pane[SHOT_PANES] = {
        {{0, 0, 0, t->width, t->height, 1}, SHOT_W, SHOT_PANE, DkBlitFlag_FilterLinear},
        {{crop_start(t->width / 5, cw, t->width), crop_start(t->height / 4, ch, t->height), 0, cw,
          ch, 1}, cw, ch, 0},
        {{0, 0, 0, cw, ch, 1}, cw, ch, 0},
    };
    DkImageView from, to;
    dkImageViewDefaults(&from, &t->img);
    from.format = nvn_window_raw_format(t->format); /* as the present copies it */
    dkImageViewDefaults(&to, &g_shot.img);
    /* After the picture's copy; the panes do not overlap. */
    dkCmdBufBarrier(cb, DkBarrier_Full, 0);
    for (uint32_t i = 0; i < SHOT_PANES; i++) {
        const DkImageRect at = {0, i * SHOT_PANE, 0, pane[i].w, pane[i].h, 1};
        g_shot.pane[i] = pane[i].from;
        dkCmdBufBlitImage(cb, &from, &g_shot.pane[i], &to, &at, pane[i].flags, 0);
    }
}

/* The dump of present n, in q's commands after the picture's copy. */
static void shot_record(NvnQueueHost *q, const NvnWinHost *w, const NvnTexHost *t, uint32_t tslot,
                        uint64_t n)
{
    const int file = shot_due(n);
    const bool free_now = !g_shot.armed && !g_shot.failed;
    if (file < 0 || !free_now || !t || !t->ok || !t->width || !t->height) {
        return;
    }
    if (o2n_diagfile_busy(&g_shot_df)) {
        ONCE("NVN: screen dump: the file before is still being written, so one is left out");
        return;
    }
    if (!shot_ready()) {
        return;
    }
    shot_copy(q->cb, t);
    dkCmdBufSignalFence(q->cb, &g_shot.fence, true);
    /* For the file's log line. */
    memcpy(g_shot.crop, w->shown_crop, sizeof(g_shot.crop));
    g_shot.present = n;
    g_shot.file = (uint32_t)file;
    g_shot.tslot = tslot;
    g_shot.tw = t->width;
    g_shot.th = t->height;
    g_shot.armed = true;
}

/* --- status overlay ------------------------------------------------------------------
 *
 * With overlay = on, text along the bottom edge of the picture: frame count,
 * rates, memory, the end of the log. It is drawn by the CPU with libnx's
 * console font, into two buffers in turn, and copied by the GPU onto the
 * swapchain image once the game's picture is there. If no present comes for
 * OVL_STALL_NS, o2n_nvn_idle presents the old picture once more from the
 * service thread, now with a banner that says the game has stalled. */
#define OVL_LINES 8u
#define OVL_LOG_LINES (OVL_LINES - 3u) /* below the status, rates and memory lines */
#define OVL_W SC_WIDTH
#define OVL_H (O2N_GLYPH_H * OVL_LINES)
#define OVL_COLS (OVL_W / O2N_GLYPH_W)
#define OVL_SLOT ((OVL_W * 4u * OVL_H + 0xfffu) & ~0xfffu) /* bytes of a buffer */
#define OVL_STALL_NS 1000000000ull
#define OVL_RATE_NS 1000000000ull
#define OVL_REDRAW_NS 250000000ull
_Static_assert(OVL_H <= SC_HEIGHT && OVL_W <= SC_WIDTH, "overlay size");
/* A 0xRRGGBB colour as an opaque RGBA8 texel. */
#define OVL_RGB(c) (0xff000000u | ((c) & 0xffu) << 16 | ((c) & 0xff00u) | ((c) >> 16 & 0xffu))
#define INK_WHITE OVL_RGB(0xFFFFFF)
#define INK_BLACK OVL_RGB(0x000000)
#define INK_TEXT OVL_RGB(0xD8DEE8)
#define INK_LOG OVL_RGB(0x9AA4B2)
#define INK_ALARM OVL_RGB(0xFF8A80)
#define PAPER OVL_RGB(0x0E1116)
#define PAPER_STATUS OVL_RGB(0x1D3557)
#define PAPER_STALL OVL_RGB(0x8A5A00)

/* The counters the rates are taken from. */
typedef struct {
    uint64_t tick, svc, ipc, presents, draws, rom_reads, rom_bytes;
} OvlCounts;

static struct {
    DkFence fence[2];
    bool fenced[2]; /* the fence was signalled at least once */
    DkMemBlock mem; /* both buffers */
    uint32_t cur; /* the buffer the GPU copies next */
    bool drawn, failed, font_tried;
    O2nFont font;
    uint64_t last_draw;
    /* Taken every OVL_RATE_NS: the counters then, and the rates since the
       time before (a 10 in the name: in tenths). */
    OvlCounts at;
    uint32_t svc_s, ipc_s, fps10, draws10, rreads_s, rmb10_s;
    uint64_t rt_heap, rt_arena; /* the runtime's own heap and GPU arena */
    /* The process's memory at the last redraw, and the least that was free. */
    uint64_t mem_used, mem_total, mem_low_free;
    /* The game's last present, for the stall present. */
    uint32_t last_q, last_w, last_idx;
    bool have_last;
    bool gpu_busy_logged;
    uint64_t last_present, last_stall, stall_presents;
    uint64_t first_present;
} g_ovl;

/* False: the console font is not one the strip can use. */
static bool ovl_font(void)
{
    O2nFont *f = &g_ovl.font;
    if (g_ovl.font_tried) {
        return f->glyphs != NULL;
    }
    g_ovl.font_tried = true;
    const PrintConsole *c = consoleGetDefault();
    if (!c || !c->font.gfx || c->font.tileWidth != O2N_GLYPH_W ||
        c->font.tileHeight != O2N_GLYPH_H) {
        O2N_ERR("NVN: no overlay: its letters are libnx's console font, whose size is not the "
                "16x16 expected");
        return false;
    }
    f->glyphs = c->font.gfx;
    f->first = c->font.asciiOffset;
    f->count = c->font.numChars;
    return true;
}

/* n in ns nanoseconds as a rate a second, scaled; it stops at the top. */
static uint32_t per_second(uint64_t n, uint64_t ns, uint32_t scale)
{
    const uint64_t rate = ns ? n * scale * 1000000000ull / ns : 0;
    return rate < UINT32_MAX ? (uint32_t)rate : UINT32_MAX;
}

static void ovl_rates(uint64_t now, uint64_t presents)
{
    const OvlCounts was = g_ovl.at;
    const uint64_t ns = armTicksToNs(now - was.tick);
    if (was.tick && ns < OVL_RATE_NS) {
        return;
    }
    OvlCounts at = {.tick = now, .presents = presents};
    at.svc = __atomic_load_n(&g_o2n_gate_stats.svc_calls, __ATOMIC_RELAXED);
    uint32_t keys;
    uint64_t fails;
    o2n_ipc_stats(&keys, &at.ipc, &fails);
    o2n_romfs_io_stats(&at.rom_reads, &at.rom_bytes);
    for (uint32_t i = 0; i < NVN_MAX_QUEUES; i++) {
        at.draws += g_nvn.queues[i].draws;
    }
    if (was.tick) {
        const uint64_t frames = at.presents - was.presents;
        g_ovl.svc_s = per_second(at.svc - was.svc, ns, 1);
        g_ovl.ipc_s = per_second(at.ipc - was.ipc, ns, 1);
        g_ovl.fps10 = per_second(frames, ns, 10);
        g_ovl.draws10 = frames ? (uint32_t)((at.draws - was.draws) * 10 / frames) : 0;
        g_ovl.rreads_s = per_second(at.rom_reads - was.rom_reads, ns, 1);
        g_ovl.rmb10_s = per_second((at.rom_bytes - was.rom_bytes) / 100000u, ns, 1);
    }
    g_ovl.at = at;
    g_ovl.rt_heap = (uint64_t)mallinfo().uordblks;
    g_ovl.rt_arena = 0;
    if (__atomic_load_n(&g_arena_up, __ATOMIC_ACQUIRE)) {
        g_ovl.rt_arena = __atomic_load_n(&g_arena.in_use, __ATOMIC_RELAXED);
    }
}

static uint64_t ovl_free(void)
{
    return g_ovl.mem_total > g_ovl.mem_used ? g_ovl.mem_total - g_ovl.mem_used : 0;
}

/* What the kernel says of the process's memory (its total is what it lets
   the process map, so what counts for running out). */
static void ovl_memory(void)
{
    const bool first = !g_ovl.mem_total;
    u64 total = 0, used = 0;
    svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    g_ovl.mem_total = total;
    g_ovl.mem_used = used;
    if (first || ovl_free() < g_ovl.mem_low_free) {
        g_ovl.mem_low_free = ovl_free();
    }
}

/* A row of the strip: the text, cut at its width, on a background as wide. */
static void ovl_line(uint32_t *px, uint32_t row, const char *text, uint32_t ink, uint32_t paper)
{
    char cells[OVL_COLS + 1];
    memset(cells, ' ', OVL_COLS);
    cells[OVL_COLS] = 0;
    memcpy(cells, text, o2n_strnlen(text, OVL_COLS));
    const uint32_t y = row * O2N_GLYPH_H;
    o2n_draw_text(px, OVL_W, OVL_W, OVL_H, 0, y, cells, &g_ovl.font, ink, paper);
}

static void ovl_render(uint32_t *px, const NvnWinHost *w, uint64_t stall_ms, uint64_t now)
{
    char t[OVL_COLS + 1];
    uint32_t row = 0;
    ovl_memory();
    if (stall_ms) {
        o2n_snprintf(t, sizeof(t),
                     " NO NEW FRAME FROM THE GAME FOR %lu s (last frame %lu)  GPU errors %u",
                     LU(stall_ms / 1000), LU(w->presents), g_dk_errors);
        ovl_line(px, row++, t, INK_WHITE, PAPER_STALL);
    } else {
        const uint64_t run =
            g_ovl.first_present ? armTicksToNs(now - g_ovl.first_present) / 1000000000ull : 0;
        o2n_snprintf(t, sizeof(t),
                     " Ounce2NX %lu:%02lu  frame %lu  %u.%u fps  %u.%u draws/frame  GPU errors %u",
                     LU(run / 60), LU(run % 60), LU(w->presents), g_ovl.fps10 / 10,
                     g_ovl.fps10 % 10, g_ovl.draws10 / 10, g_ovl.draws10 % 10, g_dk_errors);
        ovl_line(px, row++, t, INK_WHITE, PAPER_STATUS);
    }
    const uint32_t rmb = g_ovl.rmb10_s;
    o2n_snprintf(t, sizeof(t),
                 " game %u svc/s  %u IPC/s  RomFS %u reads/s %u.%u MB/s  shaders %u", g_ovl.svc_s,
                 g_ovl.ipc_s, g_ovl.rreads_s, rmb / 10, rmb % 10, g_shaders_loaded);
    ovl_line(px, row++, t, INK_TEXT, PAPER);
    const uint64_t left = ovl_free();
    o2n_snprintf(t, sizeof(t),
                 " memory %lu/%lu MiB used  free %lu (lowest %lu)  runtime heap %lu + GPU %lu MiB",
                 LU(g_ovl.mem_used >> 20), LU(g_ovl.mem_total >> 20), LU(left >> 20),
                 LU(g_ovl.mem_low_free >> 20), LU(g_ovl.rt_heap >> 20), LU(g_ovl.rt_arena >> 20));
    /* Warns when free memory falls below what the GPU maps leave the game. */
    ovl_line(px, row++, t, left < GPU_MAP_HEADROOM ? INK_ALARM : INK_TEXT, PAPER);
    char recent[OVL_LOG_LINES][OVL_COLS + 1];
    const size_t n = o2n_log_recent(&recent[0][0], sizeof(recent[0]), OVL_LOG_LINES);
    for (size_t i = 0; row < OVL_LINES; i++) {
        const char *l = i < n ? recent[i] : "";
        ovl_line(px, row++, l, *l == 'E' ? INK_ALARM : INK_LOG, PAPER);
    }
}

/* Memory the CPU draws pictures into for the GPU to copy: both sides cached,
   so what was drawn is flushed. */
static DkMemBlock drawing_block(uint32_t size)
{
    DkMemBlockMaker mm;
    dkMemBlockMakerDefaults(&mm, g_nvn.dev, size);
    mm.flags = DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuCached;
    return memblock_create(&mm);
}

/* Has the strip its two buffers? */
static bool ovl_ready(void)
{
    if (g_ovl.failed || g_ovl.mem) {
        return !g_ovl.failed;
    }
    g_ovl.mem = drawing_block(2 * OVL_SLOT);
    if (!g_ovl.mem) {
        g_ovl.failed = true;
        O2N_ERR("NVN: overlay: the status strip stays off, as it got no memory block");
        return false;
    }
    O2N_INFO("NVN: overlay = on: every picture has a status strip of %ux%u at its bottom", OVL_W,
             OVL_H);
    return true;
}

/* Draws the strip anew into the buffer that is not shown, if the GPU is done
   with that one; else it stays as it is for now. */
static void ovl_redraw(const NvnWinHost *w, uint64_t stall_ms, uint64_t now)
{
    const uint32_t to = g_ovl.drawn ? g_ovl.cur ^ 1 : 0, at = to * OVL_SLOT;
    if (g_ovl.fenced[to] && dkFenceWait(&g_ovl.fence[to], 0) != DkResult_Success) {
        return;
    }
    uint8_t *const px = (uint8_t *)dkMemBlockGetCpuAddr(g_ovl.mem) + at;
    ovl_render((uint32_t *)(void *)px, w, stall_ms, now);
    dkMemBlockFlushCpuCache(g_ovl.mem, at, OVL_SLOT);
    g_ovl.last_draw = now;
    g_ovl.cur = to;
    g_ovl.drawn = true;
}

/* Copies the strip to the bottom of the screen. With a guard of its own: an
   error costs the strip, not every present from here on. */
static void ovl_copy(DkCmdBuf cb, const DkImageView *screen, uint32_t screen_h)
{
    NvnGuard guard;
    if (GUARD_TRY(&guard)) {
        g_ovl.failed = true;
        guard_log("the overlay's status strip");
        O2N_ERR("NVN: overlay: that error ends the status strip");
        return;
    }
    const uint32_t cur = g_ovl.cur;
    const DkCopyBuf strip = copy_buf(dkMemBlockGetGpuAddr(g_ovl.mem) + cur * OVL_SLOT, 0, 0);
    const DkImageRect at = {0, screen_h - OVL_H, 0, OVL_W, OVL_H, 1};
    dkCmdBufBarrier(cb, DkBarrier_Full, 0); /* the game's picture is copied first */
    dkCmdBufCopyBufferToImage(cb, &strip, screen, &at, 0);
    dkCmdBufSignalFence(cb, &g_ovl.fence[cur], false);
    g_ovl.fenced[cur] = true;
    GUARD_END(&guard);
}

/* The strip over the bottom of the swapchain image, in q's commands after
   the game's picture. stall_ms: with the stall banner, unless 0. */
static void ovl_record(NvnQueueHost *q, const DkImageView *screen, const NvnWinHost *w,
                       uint64_t stall_ms)
{
    if (!g_o2n_gfx.overlay || g_ovl.failed || w->width < OVL_W || w->height < OVL_H ||
        !ovl_font() || !ovl_ready()) {
        return;
    }
    const uint64_t now = armGetSystemTick();
    ovl_rates(now, w->presents);
    if (!g_ovl.drawn || stall_ms || armTicksToNs(now - g_ovl.last_draw) >= OVL_REDRAW_NS) {
        ovl_redraw(w, stall_ms, now);
    }
    if (g_ovl.drawn) {
        ovl_copy(q->cb, screen, w->height);
    }
}

/* gpu_bisect's label in the picture's top-left corner: "P <phase>" at twice
   the font's size and, for scripts that read recordings, a row of BIS_BIT
   wide blocks under it, one for each bit of the phase from bit 0 (white: 1).
   All phases' labels are drawn once. */
#define BIS_COLS 6u /* characters, at twice the font's size */
#define BIS_TEXT_H (2u * O2N_GLYPH_H)
#define BIS_H (BIS_TEXT_H + 8u)
#define BIS_W (2u * O2N_GLYPH_W * BIS_COLS)
#define BIS_SLOT ((BIS_W * 4u * BIS_H + 0xfffu) & ~0xfffu) /* bytes of a label */
#define BIS_BIT 32u
#define BIS_BITS 5u
_Static_assert(BIS_W <= SC_WIDTH && BIS_H <= SC_HEIGHT && BIS_BITS * BIS_BIT <= BIS_W,
               "bisect label");

static struct {
    DkMemBlock mem;
    bool failed;
} g_bis;

static void bisect_label(uint32_t *px, uint32_t phase)
{
    enum { W = BIS_COLS * O2N_GLYPH_W };
    static uint32_t text[O2N_GLYPH_H][W];
    char t[BIS_COLS + 1];
    o2n_snprintf(t, sizeof(t), "P %-4u", phase);
    o2n_draw_text(&text[0][0], W, W, O2N_GLYPH_H, 0, 0, t, &g_ovl.font, INK_WHITE, INK_BLACK);
    for (uint32_t y = 0; y < BIS_H; y++) {
        for (uint32_t x = 0; x < BIS_W; x++) {
            if (y < BIS_TEXT_H) {
                *px++ = text[y / 2][x / 2];
            } else {
                const uint32_t bit = x / BIS_BIT;
                *px++ = bit < BIS_BITS && (phase >> bit & 1) ? INK_WHITE : INK_BLACK;
            }
        }
    }
}

static bool bisect_labels(void)
{
    if (g_bis.failed) {
        return false;
    }
    if (g_bis.mem) {
        return true;
    }
    g_bis.failed = true;
    if (!ovl_font()) {
        return false;
    }
    g_bis.mem = drawing_block(g_bisect_phases * BIS_SLOT);
    if (!g_bis.mem) {
        O2N_ERR("NVN: bisect: the pictures will not say their phase, as the labels got no memory");
        return false;
    }
    g_bis.failed = false;
    uint8_t *base = dkMemBlockGetCpuAddr(g_bis.mem);
    for (uint32_t phase = 0; phase < g_bisect_phases; phase++) {
        bisect_label((uint32_t *)(void *)(base + phase * BIS_SLOT), phase);
    }
    dkMemBlockFlushCpuCache(g_bis.mem, 0, g_bisect_phases * BIS_SLOT);
    return true;
}

/* The label of the phase the picture was drawn in, in q's commands after the
   game's picture. */
static void bisect_record(NvnQueueHost *q, const DkImageView *screen, const NvnWinHost *w)
{
    const bool fits = w->width >= BIS_W && w->height >= BIS_H;
    if (!g_bisect_n || !fits || !bisect_labels()) {
        return;
    }
    NvnGuard guard;
    if (GUARD_TRY(&guard)) {
        g_bis.failed = true;
        guard_log("the bisect phase label");
        O2N_ERR("NVN: bisect: that error ends the phase label");
        return;
    }
    const DkCopyBuf from = {
        dkMemBlockGetGpuAddr(g_bis.mem) + (DkGpuAddr)g_bisect_phase * BIS_SLOT, 0, 0};
    const DkImageRect at = {0, 0, 0, BIS_W, BIS_H, 1};
    dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
    dkCmdBufCopyBufferToImage(q->cb, &from, screen, &at, 0);
    GUARD_END(&guard);
}

/* Device reset, with ovl_fini. */
static void bisect_fini(void)
{
    const DkMemBlock labels = g_bis.mem;
    memset(&g_bis, 0, sizeof(g_bis));
    if (labels) {
        dkMemBlockDestroy(labels);
    }
}

/* Device reset: all starts anew but the font, which is the process's. */
static void ovl_fini(void)
{
    if (g_ovl.mem) {
        dkMemBlockDestroy(g_ovl.mem);
    }
    const O2nFont font = g_ovl.font;
    const bool tried = g_ovl.font_tried;
    memset(&g_ovl, 0, sizeof(g_ovl));
    g_ovl.font_tried = tried;
    g_ovl.font = font;
}

/* o2n_up_present in a guard; false: deko3d refused it, or it did not run. A
   function of its own, so that after a jump back no local of it is read. */
static __attribute__((noinline)) bool upscale_run(const NvnUpWork *w, NvnUpFences *f)
{
    NvnGuard guard;
    if (GUARD_TRY(&guard)) {
        o2n_up_failed();
        guard_log("the present upscaler");
        O2N_ERR("NVN: upscale: that error ends it: presents are stretched by the 2D engine");
        return false;
    }
    const bool ok = o2n_up_present(w, f);
    GUARD_END(&guard);
    return ok;
}

/* The present upscaler (o2n/upscale.h, nvn_upscale.c) in place of the blit:
   it fills the picture's part of swapchain image img from the crop sr of
   window texture t, on a queue of its own. The frame's commands so far are
   submitted with a fence that queue waits for, and the game's queue goes on
   once the upscaler's fence is signalled; none of its state is touched.
   False: nothing was done, the caller blits. */
static bool present_upscale(NvnQueueHost *q, NvnWinHost *w, const NvnTexHost *t,
                            const DkImageRect *sr, int img)
{
    static NvnUpFences fences;
    const O2nUpRect from = {sr->x, sr->y, sr->width, sr->height};
    const O2nUpRect to = whole_rect(w->width, w->height);
    const uint32_t mode = g_o2n_gfx.upscale;
    if (!mode || (uint32_t)img >= w->nimg || !o2n_up_wants(mode, from, to, t->format)) {
        return false;
    }
    const NvnUpWork work = {
        .mode = mode,
        .from = up_picture(t, from),
        .to = {.img = &w->images[img], .w = w->img_w, .h = w->img_h, .part = to}};
    dkCmdBufSignalFence(q->cb, &fences.before, true);
    ring_submit(q);
    const bool ok = upscale_run(&work, &fences);
    ring_begin(q); /* in either case: the present goes on */
    if (ok) {
        dkCmdBufWaitFence(q->cb, &fences.done);
    }
    return ok;
}

/* Frame generation for one game frame (o2n/lsfg.h): the frame goes into
   the session's history image the way it would go to the swapchain (the
   upscaler, else the 2D engine's stretch), then the passes run on the
   frame generation queue between two fences. Returns the history image
   (the game frame at the swapchain's size) and sets *gen to the generated
   frame, or NULL while the history fills; NULL: nothing done, the caller
   presents as usual. On any error frame generation is off for the run. */
/* Frame generation's CPU time by step, in microseconds over the frame gen diag line's 600 frames:
   the present upscaler (its submit included), the game queue's submit before the passes, the passes'
   recording and submit (o2n_lsfg_run), the status file, and the whole of fg_frame. */
static uint64_t g_fgt_up_us, g_fgt_sub_us, g_fgt_run_us, g_fgt_stat_us, g_fgt_all_us;

static inline uint64_t fgt_us(uint64_t t0)
{
    return armTicksToNs(armGetSystemTick() - t0) / 1000u;
}

static const DkImage *fg_frame(NvnQueueHost *q, NvnWinHost *w, const NvnTexHost *t,
                               const DkImageView *sv, const DkImageRect *sr, const DkImage **gen)
{
    *gen = NULL;
    const uint64_t fgt0 = armGetSystemTick();
    if (!o2n_lsfg_setup(g_nvn.dev, w->width, w->height)) {
        g_frame_gen_on = false;
        return NULL;
    }
    const DkImage *hist = o2n_lsfg_history();
    if (!hist) {
        g_frame_gen_on = false;
        return NULL;
    }
    static NvnUpFences up;
    static DkFence fg_before, fg_done;
    const O2nUpRect whole = whole_rect(w->width, w->height);
    const NvnUpWork work = {
        .mode = g_o2n_gfx.upscale,
        .from = up_picture(t, (O2nUpRect){sr->x, sr->y, sr->width, sr->height}),
        .to = {.img = hist, .w = w->width, .h = w->height, .part = whole}};
    bool filled = false;
    const uint64_t fgt_up0 = armGetSystemTick();
    if (work.mode && o2n_up_wants(work.mode, work.from.part, whole, t->format)) {
        dkCmdBufSignalFence(q->cb, &up.before, true);
        ring_submit(q);
        NvnGuard g;
        if (GUARD_TRY(&g)) {
            guard_log("the present upscaler (frame gen)");
            o2n_up_failed();
        } else {
            filled = o2n_up_present(&work, &up);
            GUARD_END(&g);
        }
        ring_begin(q);
        if (filled) {
            dkCmdBufWaitFence(q->cb, &up.done);
        }
    }
    g_fgt_up_us += fgt_us(fgt_up0);
    if (!filled) {
        DkImageView hv;
        dkImageViewDefaults(&hv, hist);
        DkImageRect dr = {0, 0, 0, w->width, w->height, 1};
        dkCmdBufBlitImage(q->cb, sv, sr, &hv, &dr, DkBlitFlag_FilterLinear, 0);
    }
    dkCmdBufSignalFence(q->cb, &fg_before, true);
    const uint64_t fgt_sub0 = armGetSystemTick();
    ring_submit(q);
    g_fgt_sub_us += fgt_us(fgt_sub0);
    volatile bool ok = false;
    NvnGuard g;
    if (GUARD_TRY(&g)) {
        guard_log("frame generation");
    } else {
        const uint64_t fgt_run0 = armGetSystemTick();
        ok = o2n_lsfg_run(&fg_before, &fg_done, gen);
        g_fgt_run_us += fgt_us(fgt_run0);
        GUARD_END(&g);
    }
    const uint64_t fgt_stat0 = armGetSystemTick();
    o2n_lsfg_flush_status();
    g_fgt_stat_us += fgt_us(fgt_stat0);
    ring_begin(q);
    if (ok) {
        dkCmdBufWaitFence(q->cb, &fg_done);
        g_fgt_all_us += fgt_us(fgt0);
        return hist;
    }
    /* Off: once this queue's work (and the upscaler's into the history
       image) is done, the session's memory goes; the caller presents the
       frame as usual. */
    *gen = NULL;
    ring_submit(q);
    dkQueueWaitIdle(q->q);
    o2n_lsfg_off();
    g_frame_gen_on = false;
    ring_begin(q);
    return NULL;
}

/* Presents by the interval they set (1, 2, 3, 4 and more; frame pacing
   report), and how often it changed: the log line for that stops after 8. */
static uint64_t g_sc_int_n[5], g_sc_int_changes;

/* Whether frame generation (o2n/lsfg.h) makes two presents of one refresh out
   of a present with this interval, the generated frame first: a game present
   that stays for 2 refreshes at the 30 fps limit, by an interval of 2 (the
   present gate) or by the game thread's wait before each present (interval 1
   with fps_limit; not g_nvn_gpu_time.fps, which is set only while the runtime feeds a
   resolution controller), with a third swapchain image. */
static bool present_generates(const NvnWinHost *w, uint64_t stall_ms, int32_t interval)
{
    static uint32_t told;
    if (!g_frame_gen_on) {
        return false;
    }
    /* Not over the loading screen: generated pictures would lack it. */
    const bool shown = !stall_ms && !__atomic_load_n(&g_o2n_gfx.starting, __ATOMIC_RELAXED);
    const bool two = interval == 2 || (interval == 1 && g_o2n_gfx.fps_limit == 30);
    if (shown && two && w->nimg >= 3) {
        return true;
    }
    if (told < 3) {
        told++;
        O2N_INFO("NVN: frame gen: not this present (%lu): stall %lu ms, swapchain images %u, "
                 "interval %d, fps_limit %u",
                 LU(w->presents) + 1, LU(stall_ms), w->nimg, interval, g_o2n_gfx.fps_limit);
    }
    return false;
}

/* The interval of this present, in refreshes, set on the swapchain. The
   game's own (nvnWindowSetPresentInterval takes effect at the next present),
   or hold, the gated frames it ends, when that is more: a game that leaves
   frames out while its interval stays 1 would run hold steps in fewer
   refreshes and be too fast.
     Returns present_generates' answer: the two presents of a generated frame
   have an interval of 1. */
static bool present_interval(NvnWinHost *w, uint64_t stall_ms, uint32_t hold)
{
    static uint32_t told;
    int32_t want = w->shown_interval < 1 ? 1 : w->shown_interval;
    if (hold < 2u * O2N_PGATE_KMAX && hold > (uint32_t)want) {
        want = (int32_t)hold;
    }
    const bool twice = present_generates(w, stall_ms, want);
    want = twice ? 1 : want;
    g_sc_int_n[want < 4 ? want : 4]++;
    if (want == w->sc_interval) {
        return twice;
    }
    g_sc_int_changes++;
    if (told < 8) {
        told++;
        O2N_INFO("NVN: from present %lu on the swapchain's interval is %d, after %d (the game "
                 "asks for %d; gated frames that end here: %u)",
                 LU(w->presents) + 1, want, w->sc_interval, w->shown_interval, hold);
    }
    w->sc_interval = want; /* also if deko3d refuses it, not to ask at each present */
    dkSwapchainSetSwapInterval(w->sc, (uint32_t)want);
    return twice;
}

/* The next swapchain image. Waiting for a free one is the display's pace, so
   calls that may go ahead of queued work are answered in the meantime
   (o2n_nvn_serve_early): a texture set-up on a game thread must not wait for
   the display. After 100 ms deko3d waits by itself. */
static int image_take(NvnQueueHost *q, NvnWinHost *w)
{
    for (uint32_t tries = 200; tries && !o2n_gfx_image_wait(500000); tries--) {
        (void)o2n_nvn_serve_early();
    }
    const int img = dkQueueAcquireImage(q->q, w->sc);
    queue_sent(q->q);
    return img;
}

static void image_present(NvnQueueHost *q, NvnWinHost *w, int img)
{
    dkQueuePresentImage(q->q, w->sc, img);
    queue_sent(q->q);
}

/* The frame gen diag line's counts and times over its 600 frames. */
static struct {
    uint32_t real, pairs, skip;
    uint64_t acq2_us, pres_gen_us, pres_real_us;
} g_fgd;

static void fg_diag_log(void)
{
    if (g_fgd.real < 600) {
        return;
    }
    extern void o2n_lsfg_diag_pull(uint64_t *, uint64_t *, uint32_t *);
    uint64_t gpu_us = 0, slice_us = 0;
    uint32_t miss_ts = 0;
    o2n_lsfg_diag_pull(&gpu_us, &slice_us, &miss_ts);
    O2N_INFO("NVN: frame gen diag: real=%u pairs=%u gen=%u skip=%u miss_ts=%u "
             "fg_gpu_us=%llu slice_wait_us=%llu acq2_us=%llu pres_gen_us=%llu pres_real_us=%llu "
             "cpu: fg_frame_us=%llu up_us=%llu sub_us=%llu run_us=%llu status_us=%llu",
             g_fgd.real, g_fgd.pairs, g_fgd.pairs, g_fgd.skip, miss_ts, (unsigned long long)gpu_us,
             (unsigned long long)slice_us, (unsigned long long)g_fgd.acq2_us,
             (unsigned long long)g_fgd.pres_gen_us, (unsigned long long)g_fgd.pres_real_us,
             (unsigned long long)g_fgt_all_us, (unsigned long long)g_fgt_up_us,
             (unsigned long long)g_fgt_sub_us, (unsigned long long)g_fgt_run_us,
             (unsigned long long)g_fgt_stat_us);
    g_fgt_all_us = g_fgt_up_us = g_fgt_sub_us = g_fgt_run_us = g_fgt_stat_us = 0;
    memset(&g_fgd, 0, sizeof(g_fgd));
}

/* Frame generation's part of a present: with a generated frame that one is
   presented on *img now, and *img and *screen become the next image, which
   gets the game's frame. False: fg_frame did nothing, the caller goes on as
   without it. */
static bool present_generated(NvnQueueHost *q, NvnWinHost *w, const NvnTexHost *t,
                              const DkImageView *sv, const DkImageRect *sr, int *img,
                              DkImageView *screen)
{
    const DkImageRect all = {0, 0, 0, w->width, w->height, 1};
    const DkImage *gen = NULL;
    const DkImage *hist = fg_frame(q, w, t, sv, sr, &gen);
    DkImageView v;
    g_fgd.real++;
    g_fgd.skip += !hist || !gen;
    if (!hist) {
        return false;
    }
    if (gen) {
        const uint64_t t_gen = armGetSystemTick();
        dkImageViewDefaults(&v, gen);
        dkCmdBufBlitImage(q->cb, &v, &all, screen, &all, 0, 0);
        ring_submit(q);
        image_present(q, w, *img);
        g_fg_pairs++;
        g_fgd.pairs++;
        g_fgd.pres_gen_us += fgt_us(t_gen);
        const uint64_t t_acquire = armGetSystemTick();
        *img = image_take(q, w);
        ring_begin(q);
        dkImageViewDefaults(screen, &w->images[*img]);
        g_fgd.acq2_us += fgt_us(t_acquire);
    }
    const uint64_t t_real = armGetSystemTick();
    dkImageViewDefaults(&v, hist);
    dkCmdBufBlitImage(q->cb, &v, &all, screen, &all, 0, 0);
    g_fgd.pres_real_us += fgt_us(t_real);
    return true;
}

/* Window texture t as the game cropped it, over the whole picture. */
static void present_picture(NvnQueueHost *q, NvnWinHost *w, const NvnTexHost *t, bool fg, int *img,
                            DkImageView *screen)
{
    /* Its bytes go to the display as they are, as on the console: read in its
       own sRGB format the 2D engine would decode them on the way and the
       picture would be far too dark. */
    DkImageView sv;
    dkImageViewDefaults(&sv, &t->img);
    sv.format = nvn_window_raw_format(t->format);
    const int32_t *crop = w->shown_crop;
    const bool whole = crop[2] <= 0 || crop[3] <= 0;
    const DkImageRect sr = {crop[0] > 0 ? (uint32_t)crop[0] : 0,
                            crop[1] > 0 ? (uint32_t)crop[1] : 0,
                            0,
                            whole ? t->width : (uint32_t)crop[2],
                            whole ? t->height : (uint32_t)crop[3],
                            1};
    const DkImageRect dr = {0, 0, 0, w->width, w->height, 1};
    mk_present(q, 1);
    /* Never flipped: for a lower-left origin the hardware flips Y while it
       rasterizes (deko3d's OriginLowerLeft), so memory is top down. */
    if (!(fg && present_generated(q, w, t, &sv, &sr, img, screen)) &&
        !present_upscale(q, w, t, &sr, *img)) {
        dkCmdBufBlitImage(q->cb, &sv, &sr, screen, &dr, DkBlitFlag_FilterLinear, 0);
    }
    fg_diag_log();
    mk_present(q, 2);
}

/* The window's crop, logged when the game changes it (8 times). */
static void crop_log(const NvnWinHost *w)
{
    static int32_t last[4];
    static uint32_t told;
    const int32_t *c = w->shown_crop;
    if (told < 8 && memcmp(last, c, sizeof(last))) {
        told++;
        memcpy(last, c, sizeof(last));
        O2N_INFO("NVN: from present %lu the window shows %d,%d %dx%d of its texture",
                 (unsigned long)w->presents + 1, c[0], c[1], c[2], c[3]);
    }
}

/* --- loading screen ------------------------------------------------------------------
 *
 * loading_screen = light or dark: while the game starts, its presents are
 * black but for a small figure in a corner. Until it draws a real picture,
 * ours goes over it, with a bar (o2n/loading.h has the rules and the drawing).
 * That moment is also the end of the start's reads ahead (o2n/romfs_start.h),
 * so the game's picture is looked at with loading_screen = off too.
 * loading_screen = ditto shows the game's own loading strip there, without a
 * bar, once it has been recorded (o2n/strip_file.h, and below), until then light.
 * Two copies of it: the CPU draws the bar into the one the GPU is done with.
 * The game's picture is looked at through a few of its texels, on every
 * LOAD_LOOK_EVERY-th present. When it is over, its memory goes. */
#define LOAD_LOOK_EVERY 4u
/* The strip begins this far in, bright: the first present stays for seconds.
   When the game stops presenting, the strip goes on from where it was. */
#define DITTO_FROM_MS 1000u
#define DITTO_STEP_MS 100u
#define LOAD_BYTES (O2N_LOADING_PIXELS * 4u)
#define LOAD_SLOT ((LOAD_BYTES + DK_MEMBLOCK_ALIGNMENT - 1) & ~(DK_MEMBLOCK_ALIGNMENT - 1))
#define LOAD_LOOK_SIZE ((O2N_LOADING_GRID * GRID_STRIDE + 0xFFFu) & ~0xFFFu)

static struct {
    DkMemBlock mem, look;
    DkImage img[2];
    DkFence fence[2], look_fence;
    bool fenced[2], looking, started, failed;
    bool draws; /* it has a picture to show */
    uint32_t cur;
    O2nLoading state;
    uint32_t *back; /* the picture's rows behind the bar */
    const O2nStrip *saved;  /* ditto's recording, NULL: it shows a picture */
    O2nStripPlace strip[2]; /* with ditto: what is on each copy, */
    uint64_t strip_ms, strip_at; /* its own time, and the start's when that was set */
    uint8_t *work;
    uint64_t first, presents, look_ms;
} g_load;

static void lscr_fini(void)
{
    block_free(&g_load.mem);
    block_free(&g_load.look);
    free(g_load.back);
    free(g_load.work);
    g_load.back = NULL;
    g_load.work = NULL;
    g_load.saved = NULL;
    g_load.fenced[0] = g_load.fenced[1] = g_load.looking = false;
}

/* The GPU is done with copy i. */
static bool lscr_idle(uint32_t i)
{
    return !g_load.fenced[i] || dkFenceWait(&g_load.fence[i], 0) == DkResult_Success;
}

static bool lscr_make(void)
{
    /* Without a recording yet, ditto shows the light picture. */
    g_load.saved = g_o2n_gfx.loading_screen == O2N_LOADING_DITTO ? o2n_strip_saved() : NULL;
    const bool ditto = g_load.saved != NULL;
    const bool dark = g_o2n_gfx.loading_screen == O2N_LOADING_DARK;
    DkImageLayout layout;
    rgba_layout(&layout, DkImageFlags_Usage2DEngine | DkImageFlags_PitchLinear, O2N_LOADING_W,
                O2N_LOADING_H, O2N_LOADING_W * 4u);
    const DkMemBlockMaker block =
        block_maker(2 * LOAD_SLOT, DkMemBlockFlags_Image | DkMemBlockFlags_CpuCached |
                                       DkMemBlockFlags_GpuCached);
    if (dkImageLayoutGetSize(&layout) > LOAD_SLOT || !(g_load.mem = memblock_create(&block)) ||
        !(ditto ? (void *)(g_load.work = malloc(O2N_STRIP_BAND_MAX))
                : (void *)(g_load.back = malloc(O2N_LOADING_BAR_H * O2N_LOADING_W * 4u)))) {
        O2N_ERR("NVN: loading screen: no memory; the game's own picture stays");
        return false;
    }
    uint8_t *px = dkMemBlockGetCpuAddr(g_load.mem);
    if (ditto) {
        for (uint32_t i = 0; i < O2N_LOADING_PIXELS; i++) {
            ((uint32_t *)(void *)px)[i] = 0xff000000u;
        }
    } else if (!o2n_loading_unpack(dark ? loading_dark_bin : loading_light_bin,
                            dark ? loading_dark_bin_size : loading_light_bin_size,
                            (uint32_t *)(void *)px)) {
        O2N_ERR("NVN: loading screen: its picture is damaged; the game's own picture stays");
        return false;
    }
    memcpy(px + LOAD_SLOT, px, LOAD_BYTES);
    if (ditto) {
        g_load.strip_ms = DITTO_FROM_MS;
        for (uint32_t i = 0; i < 2; i++) {
            uint32_t *at = (uint32_t *)(void *)(px + i * LOAD_SLOT) + O2N_STRIP_Y * O2N_LOADING_W;
            while (o2n_strip_show(g_load.saved, &g_load.strip[i], at, g_load.work,
                                  DITTO_FROM_MS) == O2N_STRIP_CHANGED) {
            }
        }
    } else {
        memcpy(g_load.back, px + O2N_LOADING_BAR_Y * O2N_LOADING_W * 4u,
               O2N_LOADING_BAR_H * O2N_LOADING_W * 4u);
    }
    dkMemBlockFlushCpuCache(g_load.mem, 0, 2 * LOAD_SLOT);
    for (uint32_t i = 0; i < 2; i++) {
        dkImageInitialize(&g_load.img[i], &layout, g_load.mem, i * LOAD_SLOT);
    }
    return true;
}

/* Asks the GPU for the samples of t; look has room for them. */
static void grid_ask(NvnQueueHost *q, const NvnTexHost *t, DkMemBlock look, DkFence *fence)
{
    DkImageView v;
    dkImageViewDefaults(&v, &t->img);
    memset(dkMemBlockGetCpuAddr(look), PROBE_FILL, LOAD_LOOK_SIZE);
    const DkGpuAddr to = dkMemBlockGetGpuAddr(look);
    for (uint32_t i = 0; i < O2N_LOADING_GRID; i++) {
        texel_copy(q->cb, &v,
                   (2 * (i % O2N_LOADING_GRID_W) + 1) * t->width / (2 * O2N_LOADING_GRID_W),
                   (2 * (i / O2N_LOADING_GRID_W) + 1) * t->height / (2 * O2N_LOADING_GRID_H),
                   to + i * GRID_STRIDE);
    }
    dkCmdBufSignalFence(q->cb, fence, true);
}

/* Whether sample i of a look is there and not black. */
static bool grid_lit(DkMemBlock look, uint32_t i)
{
    const volatile uint8_t *at = dkMemBlockGetCpuAddr(look);
    const uint32_t v = *(const volatile uint32_t *)(at + i * GRID_STRIDE);
    return v != PROBE_FILL * 0x01010101u && texel_sum(v) > 24;
}

/* What the look that was asked for has seen, once the GPU has written it. */
static void lscr_seen(void)
{
    if (!g_load.looking || dkFenceWait(&g_load.look_fence, 0) != DkResult_Success) {
        return;
    }
    g_load.looking = false;
    uint32_t lit = 0;
    for (uint32_t i = 0; i < O2N_LOADING_GRID; i++) {
        lit += o2n_loading_counts(i) && grid_lit(g_load.look, i);
    }
    const bool was = g_load.state.up;
    o2n_loading_look(&g_load.state, lit > 2, g_load.look_ms);
    if (g_load.state.up != was) {
        O2N_INFO("NVN: loading screen %s at %lu ms, present %lu (%u of the game's samples not "
                 "black)",
                 was ? "off" : "on again", LU(g_load.look_ms), LU(g_load.presents), lit);
    }
}

static void lscr_look(NvnQueueHost *q, const NvnTexHost *t, uint64_t ms)
{
    if (g_load.looking || g_load.presents % LOAD_LOOK_EVERY || !t->width || !t->height) {
        return;
    }
    grid_ask(q, t, g_load.look, &g_load.look_fence);
    g_load.looking = true;
    g_load.look_ms = ms;
}

/* Copy `to` brought on to ms: the bar, or with ditto the strip. False: the
   recording is damaged. */
static bool lscr_paint(uint32_t to, uint64_t ms, uint32_t done)
{
    const uint32_t row = O2N_LOADING_W * 4u;
    uint8_t *px = (uint8_t *)dkMemBlockGetCpuAddr(g_load.mem) + to * LOAD_SLOT;
    if (g_load.saved) {
        const uint64_t since = ms - g_load.strip_at;
        g_load.strip_ms += since < DITTO_STEP_MS ? since : DITTO_STEP_MS;
        g_load.strip_at = ms;
        const O2nStripStep step =
            o2n_strip_show(g_load.saved, &g_load.strip[to],
                           (uint32_t *)(void *)(px + O2N_STRIP_Y * row), g_load.work,
                           g_load.strip_ms);
        if (step == O2N_STRIP_CHANGED) {
            dkMemBlockFlushCpuCache(g_load.mem, to * LOAD_SLOT + O2N_STRIP_Y * row,
                                    O2N_STRIP_H * row);
        }
        return step != O2N_STRIP_BAD;
    }
    static uint32_t bar[O2N_LOADING_BAR_W * O2N_LOADING_BAR_H];
    o2n_loading_bar(bar, g_load.back, g_o2n_gfx.loading_screen == O2N_LOADING_DARK, done, ms);
    const uint32_t first = O2N_LOADING_BAR_Y * row;
    for (uint32_t y = 0; y < O2N_LOADING_BAR_H; y++) {
        memcpy(px + first + y * row + O2N_LOADING_BAR_X * 4u, bar + y * O2N_LOADING_BAR_W,
               O2N_LOADING_BAR_W * 4u);
    }
    dkMemBlockFlushCpuCache(g_load.mem, to * LOAD_SLOT + first, O2N_LOADING_BAR_H * row);
    return true;
}

static void lscr_draw(NvnQueueHost *q, const DkImageView *screen, const NvnWinHost *w, uint64_t ms,
                      uint32_t done)
{
    const uint32_t to = !g_load.cur;
    if (lscr_idle(to)) {
        if (!lscr_paint(to, ms, done)) {
            O2N_ERR("NVN: loading screen: the recording is damaged; the game's own picture stays");
            g_load.draws = false;
            return;
        }
        g_load.cur = to;
    }
    DkImageView from;
    dkImageViewDefaults(&from, &g_load.img[g_load.cur]);
    const DkImageRect sr = {0, 0, 0, O2N_LOADING_W, O2N_LOADING_H, 1};
    const DkImageRect dr = {0, 0, 0, w->width, w->height, 1};
    dkCmdBufBarrier(q->cb, DkBarrier_Full, 0); /* the game's picture is copied first */
    dkCmdBufBlitImage(q->cb, &from, &sr, screen, &dr, DkBlitFlag_FilterLinear, 0);
    dkCmdBufSignalFence(q->cb, &g_load.fence[g_load.cur], false);
    g_load.fenced[g_load.cur] = true;
}

/* --- the loading strip is recorded ---------------------------------------------------
 *
 * loading_screen = ditto, and no recording yet: after the start, the game's
 * picture is looked at for the strip it shows while it loads a world. Then
 * the strip's rows of its presents, 30 a second at most, are copied into
 * slots in turn, for the thread of strip_file.c. */
#define STRIP_LOOK_EVERY 2u
#define STRIP_PITCH (O2N_LOADING_W * 4u)
#define STRIP_SLOT                                                                                \
    ((O2N_STRIP_PIXELS * 4u + DK_MEMBLOCK_ALIGNMENT - 1) & ~(DK_MEMBLOCK_ALIGNMENT - 1))

static struct {
    DkMemBlock look, mem;
    DkFence look_fence, fence[O2N_STRIP_SLOTS];
    DkImage img[O2N_STRIP_SLOTS];
    uint32_t ms[O2N_STRIP_SLOTS];
    bool looking, off, on;       /* on: the strip is there */
    uint32_t in, out, left_out;  /* pictures asked for, handed over, and without a free slot */
    uint64_t presents, first, last;
} g_strip;

static void strip_fini(void)
{
    o2n_striprec_stop();
    block_free(&g_strip.mem);
    block_free(&g_strip.look);
    g_strip.looking = g_strip.on = false;
}

static bool strip_start(uint64_t now)
{
    DkImageLayout layout;
    rgba_layout(&layout, DkImageFlags_Usage2DEngine | DkImageFlags_PitchLinear, O2N_LOADING_W,
                O2N_STRIP_H, STRIP_PITCH);
    const DkMemBlockMaker block =
        block_maker(O2N_STRIP_SLOTS * STRIP_SLOT,
                    DkMemBlockFlags_Image | DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuCached);
    if (dkImageLayoutGetSize(&layout) > STRIP_SLOT || !(g_strip.mem = memblock_create(&block)) ||
        !o2n_striprec_start()) {
        O2N_ERR("NVN: loading strip: no memory; it is not recorded in this run");
        return false;
    }
    for (uint32_t i = 0; i < O2N_STRIP_SLOTS; i++) {
        dkImageInitialize(&g_strip.img[i], &layout, g_strip.mem, i * STRIP_SLOT);
    }
    dkMemBlockFlushCpuCache(g_strip.mem, 0, O2N_STRIP_SLOTS * STRIP_SLOT);
    g_strip.in = g_strip.out = g_strip.left_out = 0;
    g_strip.first = g_strip.last = now;
    g_strip.on = true;
    O2N_INFO("NVN: loading strip: the game shows it; it is recorded");
    return true;
}

/* Hands over what the GPU has copied. */
static void strip_give(void)
{
    while (g_strip.out < g_strip.in) {
        const uint32_t s = g_strip.out % O2N_STRIP_SLOTS;
        if (dkFenceWait(&g_strip.fence[s], 0) != DkResult_Success) {
            return;
        }
        dkMemBlockFlushCpuCache(g_strip.mem, s * STRIP_SLOT, STRIP_SLOT);
        const uint8_t *px = (const uint8_t *)dkMemBlockGetCpuAddr(g_strip.mem) + s * STRIP_SLOT;
        o2n_striprec_give(s, (const uint32_t *)(const void *)px, g_strip.ms[s]);
        g_strip.out++;
    }
}

static void strip_copy(NvnQueueHost *q, const NvnTexHost *t, uint64_t now)
{
    const uint32_t s = g_strip.in % O2N_STRIP_SLOTS;
    if (g_strip.in - g_strip.out >= O2N_STRIP_SLOTS || !o2n_striprec_free(s)) {
        g_strip.left_out++;
        return;
    }
    DkImageView from, to;
    dkImageViewDefaults(&from, &t->img);
    from.format = nvn_window_raw_format(t->format); /* as the present copies it */
    dkImageViewDefaults(&to, &g_strip.img[s]);
    const uint32_t y = O2N_STRIP_Y * t->height / O2N_LOADING_H;
    const DkImageRect sr = {0, y, 0, t->width, O2N_STRIP_H * t->height / O2N_LOADING_H, 1};
    const DkImageRect dr = {0, 0, 0, O2N_LOADING_W, O2N_STRIP_H, 1};
    dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
    dkCmdBufBlitImage(q->cb, &from, &sr, &to, &dr, DkBlitFlag_FilterLinear, 0);
    dkCmdBufSignalFence(q->cb, &g_strip.fence[s], true);
    g_strip.ms[s] = (uint32_t)(armTicksToNs(now - g_strip.first) / 1000000u);
    g_strip.last = now;
    g_strip.in++;
}

/* After the start, in q's commands after the game's picture t. */
static void strip_record(NvnQueueHost *q, const NvnTexHost *t)
{
    const uint64_t now = armGetSystemTick();
    if (g_strip.on) {
        strip_give();
        if (!o2n_striprec_done()) {
            /* A little less than a step, or every other one of 60 a second is missed. */
            if (armTicksToNs(now - g_strip.last) >= (O2N_STRIP_STEP_MS - 5u) * 1000000ull ||
                !g_strip.in) {
                strip_copy(q, t, now);
            }
        } else if (g_strip.out == g_strip.in && o2n_striprec_over()) {
            O2N_INFO("NVN: loading strip: %u pictures copied, %u left out", g_strip.in,
                     g_strip.left_out);
            strip_fini();
        }
        return;
    }
    if (!g_strip.look && !(g_strip.look = probe_block(LOAD_LOOK_SIZE))) {
        g_strip.off = true;
        return;
    }
    if (g_strip.looking) {
        if (dkFenceWait(&g_strip.look_fence, 0) != DkResult_Success) {
            return;
        }
        g_strip.looking = false;
        bool lit[O2N_LOADING_GRID];
        for (uint32_t i = 0; i < O2N_LOADING_GRID; i++) {
            lit[i] = grid_lit(g_strip.look, i);
        }
        if (o2n_strip_grid(lit)) {
            g_strip.off = !strip_start(now);
            return;
        }
    }
    if (g_strip.presents++ % STRIP_LOOK_EVERY == 0) {
        grid_ask(q, t, g_strip.look, &g_strip.look_fence);
        g_strip.looking = true;
    }
}

/* In q's commands after the game's picture t (NULL: it has none). */
static void lscr_record(NvnQueueHost *q, const DkImageView *screen, const NvnWinHost *w,
                        const NvnTexHost *t)
{
    if (g_load.failed) {
        return;
    }
    if (g_load.started && g_load.state.over) {
        lscr_seen();
        if (g_load.look && !g_load.looking && lscr_idle(0) && lscr_idle(1)) {
            O2N_INFO("NVN: loading screen: over, its memory is given back");
            lscr_fini();
            o2n_strip_drop();
            o2n_start_reads_end(true);
        }
        if (g_load.look || g_strip.off || !t || !t->width || !t->height ||
            !(g_strip.on || o2n_strip_wanted())) {
            return;
        }
        NvnGuard sg;
        if (GUARD_TRY(&sg)) {
            guard_log("the loading strip's recording");
            g_strip.off = true;
            return;
        }
        strip_record(q, t);
        GUARD_END(&sg);
        return;
    }
    NvnGuard g;
    if (GUARD_TRY(&g)) {
        guard_log("the loading screen");
        O2N_ERR("NVN: loading screen: off after that error");
        g_load.failed = true;
        __atomic_store_n(&g_o2n_gfx.starting, false, __ATOMIC_RELAXED);
        o2n_start_reads_end(false);
        return;
    }
    const uint64_t now = armGetSystemTick();
    if (!g_load.started) {
        g_load.started = true;
        g_load.first = now;
        o2n_loading_start(&g_load.state, o2n_start_reads_total());
        g_load.failed = !(g_load.look = probe_block(LOAD_LOOK_SIZE));
        if (g_load.failed) {
            o2n_start_reads_end(false);
        }
        g_load.draws = !g_load.failed && g_o2n_gfx.loading_screen < O2N_LOADING_OFF && lscr_make();
        const bool ditto = g_o2n_gfx.loading_screen == O2N_LOADING_DITTO;
        O2N_INFO("NVN: loading screen: %s%s, %s after %lu ms",
                 o2n_loading_names[g_o2n_gfx.loading_screen],
                 ditto && !g_load.saved ? " (not saved yet: light)" : "",
                 g_load.draws ? "up" : "not shown",
                 LU(armTicksToNs(armGetSystemTick() - now) / 1000000u));
    }
    if (!g_load.failed) {
        const uint64_t ms = armTicksToNs(now - g_load.first) / 1000000u;
        lscr_seen();
        if (t) {
            lscr_look(q, t, ms);
        }
        g_load.presents++;
        uint64_t reads, bytes;
        o2n_romfs_io_stats(&reads, &bytes);
        const uint32_t done = o2n_loading_progress(&g_load.state, bytes, ms);
        __atomic_store_n(&g_o2n_gfx.starting, g_load.state.up, __ATOMIC_RELAXED);
        if (g_load.state.up && g_load.draws) {
            lscr_draw(q, screen, w, ms, done);
        }
    }
    GUARD_END(&g);
}

/* What one picture on the screen was made of. */
typedef struct {
    uint32_t tslot; /* the window texture */
    bool copied;    /* it had an image */
} Shown;

/* The next swapchain image, and how long it was waited for. of_game: the
   wait is told to the game's side (o2n/gfx.h acq_wait), before the frame
   trace. */
static int present_acquire(NvnQueueHost *q, NvnWinHost *w, bool of_game)
{
    const uint64_t start = armGetSystemTick();
    const int img = image_take(q, w);
    const uint64_t waited = armGetSystemTick() - start;
    g_acquire_ticks += waited;
    if (of_game) {
        __atomic_store_n(&g_o2n_gfx.acq_wait, waited, __ATOMIC_RELAXED);
        __atomic_add_fetch(&g_o2n_gfx.acq_seq, 1u, __ATOMIC_RELEASE);
    }
    nvn_ft_service(NVN_FT_SV_ACQUIRE, (uint32_t)(armTicksToNs(waited) / 1000u), (uint32_t)img);
    return img;
}

/* For a window texture without an image. */
static void present_grey(NvnQueueHost *q, const DkImageView *screen)
{
    static const float k_grey[4] = {0.1f, 0.1f, 0.1f, 1.0f};
    ONCE("NVN: dark grey is presented, as the game's window texture is without an image");
    rt_bind(q->cb, &q->rs, NULL, &screen, 1, NULL);
    dkCmdBufClearColor(q->cb, 0, DkColorMask_RGBA, k_grey);
}

/* What the diagnostics take from a present of the game: the probe and the
   screen dump before it, if the GPU has them, and then its own. */
static void present_probes(NvnQueueHost *q, const NvnWinHost *w, const DkImageView *screen,
                           const NvnTexHost *image, const NvnTexHost *t, uint32_t tslot)
{
    const uint64_t n = w->presents + 1;
    probe_read();
    probe_record(q, screen, w->width, w->height, w->height - OVL_H + 4, image, tslot, n);
    shot_write();
    shot_record(q, w, t, tslot, n);
    crop_log(w);
}

/* One picture on the screen: window texture idx (dark grey if it has no
   image) with the strip over it, and for a present of the game the
   diagnostics that go with one. stall_ms: 0, or how long the game has not
   presented (o2n_nvn_idle). hold: the gated frames it ends (0: none). */
static Shown present_frame(NvnQueueHost *q, NvnWinHost *w, uint32_t idx, uint64_t stall_ms,
                           uint32_t hold)
{
    const bool of_game = !stall_ms;
    const bool fg = present_interval(w, stall_ms, hold);
    output_follow(w, false);
    int img = present_acquire(q, w, of_game);

    const uint64_t waits = g_ringwait_ticks;
    ring_begin(q);
    const uint32_t tslot = idx < NVN_WINDOW_TEXTURES ? w->tex[idx] : 0;
    const NvnTexHost *const t = nvn_tex_host(tslot);
    const NvnTexHost *const image = t && t->ok ? t : NULL;
    DkImageView screen;
    dkImageViewDefaults(&screen, &w->images[img]);
    if (image) {
        present_picture(q, w, image, fg, &img, &screen);
    } else {
        present_grey(q, &screen);
    }
    lscr_record(q, &screen, w, image);
    ovl_record(q, &screen, w, stall_ms);
    bisect_record(q, &screen, w);
    if (of_game) {
        present_probes(q, w, &screen, image, t, tslot);
    }
    mk_present(q, 3);
    ring_submit(q);
    g_pring_ticks += g_ringwait_ticks - waits; /* only what this present waited */

    const uint64_t start = armGetSystemTick();
    image_present(q, w, img);
    g_qpresent_ticks += armGetSystemTick() - start;
    return (Shown){tslot, image != NULL};
}

/* The crop an NC_PRESENT call carries in a[4] and a[5], two halves each
   (nvn.c nvnQueuePresentTexture). */
static void present_crop(const NvnCall *c, int32_t crop[4])
{
    _Static_assert(sizeof(c->a[0]) == 2 * sizeof(crop[0]), "two to a word");
    memcpy(crop, &c->a[4], 4 * sizeof(crop[0]));
}

/* For the stall banner (o2n_nvn_idle): what is on the screen, since when. */
static void ovl_present_seen(uint32_t qslot, uint32_t wslot, uint32_t idx, uint64_t now)
{
    g_ovl.first_present = g_ovl.first_present ? g_ovl.first_present : now;
    g_ovl.last_present = now;
    g_ovl.last_q = qslot;
    g_ovl.last_w = wslot;
    g_ovl.last_idx = idx;
    g_ovl.have_last = true;
    g_ovl.gpu_busy_logged = false;
}

/* What goes by the game's presents, at its n-th. */
static void present_steps(uint32_t qslot, uint64_t n)
{
    bisect_tick(n);
    /* The frame's timestamps, then the older reports that can be read. */
    fp_present(qslot);
    ts_poll();
    o2n_saltynx_present();
    pass_present(n);
    cap_present(n);
    dd_present(n);
    big_idle(n);
    const uint32_t frame = __atomic_add_fetch(&g_o2n_gfx.frames, 1, __ATOMIC_RELAXED);
    early_trim(frame, O2N_PREMAP_WAIT);
}

/* A present of the game, with the crop and the interval of the moment it was
   asked for, and everything that counts by presents. */
static uint32_t present(uint32_t qslot, uint32_t wslot, uint32_t idx, const int32_t crop[4],
                        int32_t interval)
{
    NvnQueueHost *const q = &g_nvn.queues[qslot - 1];
    NvnWinHost *const w = &g_nvn.wins[wslot - 1];
    if (!w->sc || !q->q) {
        return k_fail;
    }
    memcpy(w->shown_crop, crop, sizeof(w->shown_crop));
    w->shown_interval = interval;
    const Shown shown = present_frame(q, w, idx, 0, g_present_group);
    const uint64_t n = ++w->presents;
    g_shown_gen++;
    g_sc_nimg = w->nimg;
    present_steps(qslot, n);
    const uint64_t now = armGetSystemTick();
    ovl_present_seen(qslot, wslot, idx, now);
    if (n % 64 == 0) {
        flush_missing();
    }
    const bool power_of_two = !(n & (n - 1));
    if (n == 3 || power_of_two) {
        O2N_INFO("NVN: present %lu (texture slot %u, %s); deko3d errors up to now: %u, uptime %lu "
                 "ms",
                 LU(n), shown.tslot, shown.copied ? "copied" : "no image", g_dk_errors,
                 LU(armTicksToNs(now) / 1000000u));
    }
    return 0;
}

/* --- pending presents (gpu_present_wait = game) ----------------------------------
 *
 * When every swapchain image is in use, a present would block the replay
 * until the display lets one go, and the GPU would have nothing to do. So it
 * is put on a list, and the replay goes on with the frame after it. Presents
 * leave the list first in, first out, as images come free; that is checked by
 * o2n_nvn_post_step ahead of every queued call, and by the idle service loop
 * at intervals of NVN_PP_SLICE_NS. presents_run counts a present when it
 * leaves the list.
 *
 * The delay must not change the picture. Three things see to that: the game
 * cannot acquire the window texture before its present has run (nvn.c
 * acquire_wait_at), and work it queues too early is held (NvnPostEntry.need);
 * before a call that would write or free the texture, the presents that need
 * it are run (pp_hazard). The copy to the swapchain goes to the game's queue
 * and so comes after work queued during the delay. Everything here belongs to
 * the service thread, except presents_run. */
#define PP_MAX 4u /* more than presents queued and not run (NVN_POST_PRESENTS_AHEAD) */
#define PP_LONG_NS 200000000ull
typedef struct {
    NvnCall c;
    uint64_t since; /* set aside at */
} PendingPresent;
static PendingPresent g_pp[PP_MAX];
static uint32_t g_pp_head, g_pp_tail; /* set aside, run: free-running */
static uint64_t g_pp_count, g_pp_ticks; /* for frame pacing: how many, how long */

static inline bool pp_any(void)
{
    return g_pp_head != g_pp_tail;
}

bool o2n_nvn_presents_pending(void)
{
    return pp_any();
}

/* Whether the oldest may run: an image is free, or it has waited PP_LONG_NS.
   A free image is told by the window's buffer event alone, and no present may
   depend on that for ever: after so long it goes and waits in deko3d. */
static bool pp_ready(void)
{
    if (!pp_any()) {
        return false;
    }
    if (!o2n_gfx_image_wait(0)) {
        const uint64_t since = g_pp[g_pp_tail % PP_MAX].since;
        const uint64_t ns = armTicksToNs(armGetSystemTick() - since);
        static uint32_t told;
        const bool overdue = ns >= PP_LONG_NS;
        if (overdue && told++ < 4) {
            O2N_INFO("NVN: the window's buffer event did not come in the %lu ms a present has "
                     "waited: it now waits for its swapchain image in deko3d",
                     LU(ns / 1000000ull));
        }
        return overdue;
    }
    return true;
}

/* The queue and window an NC_PRESENT names exist. */
static bool present_valid(const NvnCall *c)
{
    const uint32_t q = (uint32_t)c->a[0];
    return q - 1 < NVN_MAX_QUEUES && c->a[1] && c->a[1] <= NVN_MAX_WINDOWS;
}

/* An NC_PRESENT call run now. */
static uint32_t present_run(const NvnCall *c)
{
    g_present_group = NVN_PRESENT_HOLD(c->a[3]);
    g_present_steps = NVN_PRESENT_STEPS(c->a[3]);
    if (!present_valid(c)) {
        return k_fail;
    }
    int32_t crop[4];
    present_crop(c, crop);
    return present((uint32_t)c->a[0], (uint32_t)c->a[1], (uint32_t)c->a[2], crop,
                   (int32_t)(uint32_t)(c->a[2] >> 32));
}

/* Sets present c aside. False: no room, or nothing there to present to; it
   then runs at once, after those set aside. */
static bool pp_add(const NvnCall *c)
{
    if (g_pp_head - g_pp_tail >= PP_MAX || !present_valid(c) ||
        !g_nvn.queues[(uint32_t)c->a[0] - 1].q || !g_nvn.wins[c->a[1] - 1].sc) {
        return false;
    }
    PendingPresent *pp = &g_pp[g_pp_head % PP_MAX];
    pp->c = *c;
    pp->since = armGetSystemTick();
    g_pp_head++;
    return true;
}

/* A queued present is over: game threads wait for the count. */
static void presents_run_add(void)
{
    __atomic_add_fetch(&g_nvn_post.presents_run, 1, __ATOMIC_RELEASE);
    svcSignalToAddress(&g_nvn_post.presents_run, SignalType_Signal, 0, -1);
}

static void pp_run(void)
{
    const PendingPresent pp = g_pp[g_pp_tail++ % PP_MAX];
    g_pp_count++;
    g_pp_ticks += armGetSystemTick() - pp.since;
    (void)present_run(&pp.c);
    presents_run_add();
}

/* Whether queued present number `at` has run. */
static bool present_has_run(uint32_t at)
{
    return (int32_t)(__atomic_load_n(&g_nvn_post.presents_run, __ATOMIC_ACQUIRE) - at) >= 0;
}

/* Runs those set aside up to present number at; 0: all. */
static void pp_flush(uint32_t at)
{
    while (pp_any() && !(at && present_has_run(at))) {
        pp_run();
    }
}

/* Runs them all if one shows window texture tex or a texture of pool slot
   pool (0: not asked for). */
static void pp_flush_for(uint32_t tex, uint32_t pool)
{
    for (uint32_t i = g_pp_tail; i != g_pp_head; i++) {
        const NvnCall *c = &g_pp[i % PP_MAX].c;
        const uint32_t idx = (uint32_t)c->a[2];
        const uint32_t slot = idx < NVN_WINDOW_TEXTURES ? g_nvn.wins[c->a[1] - 1].tex[idx] : 0;
        const NvnTexHost *t = nvn_tex_host(slot);
        if (slot && (slot == tex || (pool && t && t->pool == pool))) {
            pp_flush(0);
            return;
        }
    }
}

/* The service calls that must not overtake queued presents, and which of
   those: all, the ones that show the texture or one of the pool that argument
   `arg` names (it goes away, is written, or is mapped anew), or those a sync
   says. With `only`, just the calls whose argument only - 1 is `is`. */
enum { PP_FREE, PP_ALL, PP_TEX, PP_POOL, PP_SYNC };
static const struct {
    uint8_t which, arg, only, is;
} k_pp_before[NC_SYNC_FINI + 1] = {
    [NC_TEX_FINI] = {PP_TEX, 0, 0, 0},
    [NC_TEXELS] = {PP_TEX, 1, 1 + 2, 0},      /* not reads */
    [NC_POOL_BLOCK] = {PP_POOL, 0, 1 + 1, 1}, /* the memory goes away */
    [NC_VMAP] = {PP_POOL, 0, 0, 0},
    /* What follows on the queue may draw into the window texture of the sync
       it waits for. */
    [NC_QUEUE_WAIT] = {PP_SYNC, 1, 0, 0},
    /* A present that is not queued keeps the order; the others change
       windows, queues or the device, or test the GPU. */
    [NC_PRESENT] = {PP_ALL, 0, 0, 0},
    [NC_WIN_INIT] = {PP_ALL, 0, 0, 0},
    [NC_WIN_FINI] = {PP_ALL, 0, 0, 0},
    [NC_QUEUE_FINI] = {PP_ALL, 0, 0, 0},
    [NC_DEVICE_RESET] = {PP_ALL, 0, 0, 0},
    [NC_GUARD_TEST] = {PP_ALL, 0, 0, 0},
};

/* Before service call c runs: the presents it must not overtake. */
static void pp_hazard(const NvnCall *c)
{
    const uint32_t op = c->op <= NC_SYNC_FINI ? c->op : 0;
    const uint32_t only = k_pp_before[op].only;
    if (only && c->a[only - 1] != k_pp_before[op].is) {
        return;
    }
    const uint32_t slot = (uint32_t)c->a[k_pp_before[op].arg];
    switch (k_pp_before[op].which) {
    case PP_ALL:
        pp_flush(0);
        break;
    case PP_TEX:
        pp_flush_for(slot, 0);
        break;
    case PP_POOL:
        pp_flush_for(0, slot);
        break;
    case PP_SYNC:
        if (slot - 1 < NVN_MAX_SYNCS) {
            const NvnSyncHost *const s = &g_nvn.syncs[slot - 1];
            if (__atomic_load_n(&s->state, __ATOMIC_ACQUIRE) == 3) {
                pp_flush(__atomic_load_n(&s->present_at, __ATOMIC_RELAXED));
            }
        }
        break;
    default: /* The rest may run before the queued presents. */
        break;
    }
}

/* The service thread has nothing to do: when the game has not presented for a
   while, its last picture goes up again with the overlay's stall banner, once
   every OVL_STALL_NS. */
void o2n_nvn_idle(void)
{
    if (!g_o2n_gfx.overlay || g_ovl.failed || !g_ovl.have_last || pp_any() ||
        !__atomic_load_n(&g_nvn.device_up, __ATOMIC_ACQUIRE)) {
        return;
    }
    const uint64_t now = armGetSystemTick();
    const uint64_t stalled = armTicksToNs(now - g_ovl.last_present);
    const bool shown = g_ovl.last_stall > g_ovl.last_present &&
                       armTicksToNs(now - g_ovl.last_stall) < OVL_STALL_NS;
    if (stalled < OVL_STALL_NS || shown) {
        return;
    }
    NvnWinHost *const w = &g_nvn.wins[g_ovl.last_w - 1];
    NvnQueueHost *const q = &g_nvn.queues[g_ovl.last_q - 1];
    g_ovl.last_stall = now;
    if (!w->sc || !q->q) {
        return;
    }
    const bool dead = dkQueueIsInErrorState(q->q);
    if (dead) {
        ONCE("NVN: overlay: the screen cannot show that the game stalls, as the queue it presents "
             "on is in its error state");
        return;
    }
    const unsigned long ms = (unsigned long)(stalled / 1000000ull);
    /* With the last present still on the GPU, taking an image could hold the
       service thread. That is worth a note only: a long GPU frame (a first
       scene frame can take seconds); a GPU that stops is the watchdog's. */
    const bool busy =
        g_ovl.fenced[g_ovl.cur] && dkFenceWait(&g_ovl.fence[g_ovl.cur], 0) != DkResult_Success;
    if (busy && !g_ovl.gpu_busy_logged) {
        O2N_INFO("NVN: the game's last present (frame %lu) is still on the GPU after %lu ms, so "
                 "the screen cannot show the stall",
                 LU(w->presents), ms);
        g_ovl.gpu_busy_logged = true;
    }
    if (busy) {
        return;
    }
    NvnGuard guard;
    if (GUARD_TRY(&guard)) {
        g_ovl.failed = true;
        guard_log("the overlay's stall present");
        return;
    }
    (void)present_frame(q, w, g_ovl.last_idx, ms, 0);
    GUARD_END(&guard);
    const uint64_t n = ++g_ovl.stall_presents;
    if (n <= 3 || !(n & (n - 1))) {
        O2N_INFO("NVN: for %lu ms the game has presented nothing after frame %lu: that picture is "
                 "shown once more, with the stall banner (time %lu)",
                 ms, (unsigned long)w->presents, (unsigned long)n);
    }
}

/* --- syncs and waits ------------------------------------------------------------------
 *
 * Who runs what: fences are signalled, published and waited for in deko3d on
 * the service thread. Game threads read NvnSyncHost with atomics alone and
 * look at a fence's GPU semaphore themselves (nvn.c sync_wait_here), which is
 * what sync_publish gives them. */

/* Fences published on each queue so far. */
uint32_t g_nvn_sync_pub[NVN_MAX_QUEUES];

/* The fence just signalled for sync h on the queue of index qi: its semaphore
   and value become the sync's current pair and the pair before is kept
   (`before`). A sequence lock (point_seq odd while it is written) lets readers
   see a pair whole; last_number ties it to the queue's count, which goes up
   last. */
static void sync_publish(NvnSyncHost *h, uint32_t qi)
{
    volatile uint32_t *sem;
    uint32_t val;
    if (!o2n_dk_fence_semaphore(&h->fence, &sem, &val)) {
        sem = NULL;
        val = 0;
    }
    const uint32_t n = __atomic_load_n(&g_nvn_sync_pub[qi], __ATOMIC_RELAXED) + 1u;
    const uint32_t seq = h->point_seq; /* written here only */
#define PUT(field, v) __atomic_store_n(&h->field, (v), __ATOMIC_RELAXED)
    PUT(point_seq, seq + 1u);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    /* The pair until now, */
    PUT(before.sem, h->last.sem);
    PUT(before.value, h->last.value);
    PUT(before.queue, h->last.queue);
    /* and the new one. */
    PUT(last.sem, sem);
    PUT(last.value, val);
    PUT(last.queue, qi);
    PUT(last_number, n);
#undef PUT
    __atomic_store_n(&h->point_seq, seq + 2u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_nvn_sync_pub[qi], n, __ATOMIC_RELEASE);
}

/* A game thread saw its sync pass and wants the reports before it converted
   before the game reads them (NC_SYNC_POLL does that for waits that come
   here). */
void o2n_nvn_ts_serve(void)
{
    const uint32_t want = __atomic_load_n(&g_nvn_ts.want, __ATOMIC_ACQUIRE);
    if (want != __atomic_load_n(&g_nvn_ts.done, __ATOMIC_RELAXED)) {
        ts_poll();
        __atomic_store_n(&g_nvn_ts.done, want, __ATOMIC_RELEASE);
        svcSignalToAddress(&g_nvn_ts.done, SignalType_Signal, 0, -1);
    }
}

/* A fence of earlier work, 4 s at most and in slices: a GPU channel that has
   failed never passes it. */
static void fence_settle(DkFence *f)
{
    for (uint32_t slice = 0; slice < 40; slice++) {
        if (dkFenceWait(f, 100000000) != DkResult_Timeout) {
            return;
        }
    }
}

/* gpu_sync_ahead (o2n/config.h). With the present gate some frames are never
   shown. The game's work on such a frame need not wait for the GPU to finish
   the shown one before it, so the gate's thread is let go early: if a[2] of
   the call marks the wait and the sync's newest fence comes from a shown
   frame (NvnSyncHost ahead), it is enough that the service thread has run the
   fence. It cannot run away: the fence of the frame that is not shown is
   waited for as usual, as is every fence once a shown frame submits, which
   leaves the GPU behind by one shown frame or less. The fences that were
   answered early are in g_sa_fence. Service calls that read what the GPU
   writes, or might free memory it uses, wait for them first; only those in
   sync_ahead_free do not. */
enum { SA_FENCES = 4 };
static uint32_t g_sa_n;
static DkFence g_sa_fence[SA_FENCES];
static uint32_t g_sync_ahead_mode;
static bool g_sync_ahead; /* in the frames now */
/* For the frame pacing summary: waits answered so, calls that then had to
   wait, and for how many ticks. */
static uint64_t g_sa_answers, g_sa_settles, g_sa_ticks;

/* gpu_sync_ahead */
void o2n_nvn_set_sync_ahead(uint32_t mode)
{
    g_sync_ahead_mode = mode;
    g_sync_ahead = mode == O2N_SYNC_AHEAD_ON;
}

/* Waits for all of g_sa_fence. */

static void sync_ahead_settle(void)
{
    const uint64_t t0 = armGetSystemTick();
    uint32_t late = 0;
    for (DkFence *f = g_sa_fence; f < g_sa_fence + g_sa_n; f++) {
        if (dkFenceWait(f, 0) != DkResult_Success) {
            late++;
            fence_settle(f);
        }
    }
    g_sa_n = 0;
    if (late) {
        g_sa_settles++;
        g_sa_ticks += armGetSystemTick() - t0;
    }
}

/* Calls that leave the GPU's earlier work alone: they only add work after it
   that touches no memory of it (an unshown frame's submit has its draws left
   out), or only compute. */
static bool sync_ahead_free(const NvnCall *c)
{
    return c->op == NC_QUEUE_FENCE || c->op == NC_QUEUE_WAIT || c->op == NC_SYNC_POLL ||
           c->op == NC_SYNC_FINI || c->op == NC_SAMPLER_DESC || c->op == NC_SHADER_SEEN ||
           (c->op == NC_SUBMIT && (c->a[2] & NVN_SUBMIT_UNSHOWN));
}

/* gpu_frame_ahead (NvnFrameAhead; docs/architecture.md, "Frame
   ahead"): the game has been told that its frame is done while the GPU still
   works on it. Until the fence passes, frame_ahead_settle holds up each call
   that would show the difference, by freeing or changing what that work uses
   or by reading its results. */
NvnFrameAhead g_nvn_fa;
static uint32_t g_fa_mode; /* the setting */

void o2n_nvn_set_frame_ahead(uint32_t mode)
{
    g_fa_mode = mode;
    __atomic_store_n(&g_nvn_fa.on, mode == O2N_FRAME_AHEAD_ON, __ATOMIC_RELAXED);
}

static bool tex_init_rekinds(const NvnCall *c);

/* Calls that need not wait for it. Submits, presents, fences and waits come
   after that work in queue order, and setting up or finalizing a texture
   leaves alone the images queued commands use (o2n/texkeep.h). */
static bool frame_ahead_free(const NvnCall *c)
{
    const uint32_t always = 1u << NC_SUBMIT | 1u << NC_PRESENT | 1u << NC_QUEUE_FENCE |
                            1u << NC_QUEUE_WAIT | 1u << NC_SYNC_POLL | 1u << NC_TEX_FINI |
                            1u << NC_SAMPLER_DESC | 1u << NC_RANGE;
    if (c->op < 32 && (always >> c->op & 1)) {
        return true;
    }
    switch (c->op) {
    case NC_TEX_INIT:
        /* Not so for a depth set-up that can give pages under the frame's
           draws another kind: rekind goes ahead without the GPU. */
        return !tex_init_rekinds(c);
    case NC_POOL_BLOCK:
        /* A new pool's block, or memory a new pool never wrote: nothing
           queued uses it. Not so a block that goes away (1). */
        return c->a[1] != 1;
    case NC_SYNC_FINI:
        /* The frame's own sync stays: another could take its slot and clear
           the fence before the settle reads it. */
        return c->a[0] != __atomic_load_n(&g_nvn_fa.pending, __ATOMIC_ACQUIRE);
    }
    return false;
}

#define NC_OPS 32 /* the service call ops counted one by one (stall report, summaries) */

/* Which calls made a frame settle, for the summary. */
static uint64_t g_fa_settle_op[NC_OPS];

/* A fence as deko3d tests it: passed once the word at sem has reached val. */
typedef struct {
    volatile uint32_t *sem;
    uint32_t val;
} FenceWord;

static bool fence_word_passed(const FenceWord *w)
{
    return (int32_t)(*w->sem - w->val) >= 0;
}

/* The fence a game thread was last answered early for (nvn.c writes it under
   the sequence lock g_nvn_fa.seq). sem NULL: it is being written just now. */
static FenceWord frame_ahead_word(void)
{
    const uint32_t seq = __atomic_load_n(&g_nvn_fa.seq, __ATOMIC_ACQUIRE);
    FenceWord w;
    w.sem = __atomic_load_n(&g_nvn_fa.sem, __ATOMIC_RELAXED);
    w.val = __atomic_load_n(&g_nvn_fa.value, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    const bool whole = !(seq & 1u) && __atomic_load_n(&g_nvn_fa.seq, __ATOMIC_RELAXED) == seq;
    w.sem = whole ? w.sem : NULL;
    return w;
}

/* Waits, for a call of kind op, until the GPU has passed the fence a game
   thread was answered early for. When the sync has been fenced again since,
   its word is looked at every 0.1 ms, not to wait for that newer fence.
   Without a word the sync's latest fence is waited for, which is never the
   earlier one. */
static void frame_ahead_settle(uint32_t op)
{
    const uint32_t slot = __atomic_exchange_n(&g_nvn_fa.pending, 0u, __ATOMIC_ACQ_REL);
    if (!slot || slot > NVN_MAX_SYNCS) {
        return;
    }
    NvnSyncHost *const h = &g_nvn.syncs[slot - 1];
    const FenceWord w = frame_ahead_word();
    if (w.sem ? fence_word_passed(&w) : dkFenceWait(&h->fence, 0) == DkResult_Success) {
        return;
    }
    const uint64_t start = armGetSystemTick(), most_ns = 4000000000ull;
    const bool newest = !w.sem || (__atomic_load_n(&h->last.sem, __ATOMIC_RELAXED) == w.sem &&
                                   __atomic_load_n(&h->last.value, __ATOMIC_RELAXED) == w.val);
    if (newest) {
        fence_settle(&h->fence);
    }
    while (!newest && !fence_word_passed(&w) &&
           armTicksToNs(armGetSystemTick() - start) < most_ns) {
        svcSleepThread(100000);
    }
    g_nvn_fa.settle_ticks += armGetSystemTick() - start;
    g_nvn_fa.settles++;
    if (op < NC_OPS) {
        g_fa_settle_op[op]++;
    }
}

/* Whether fences the game queued for the sync have not run yet. (A sync made
   again while one was queued counts one more run than queued: none.) */
static bool sync_fence_queued(const NvnSyncHost *s)
{
    const uint32_t posted = __atomic_load_n(&s->posted, __ATOMIC_ACQUIRE);
    return (int32_t)(posted - __atomic_load_n(&s->done, __ATOMIC_ACQUIRE)) > 0;
}

/* The wait on a fenced sync s, up to ns, as an NVN wait result. */
static uint32_t sync_fence_wait(NvnSyncHost *s, uint64_t ns)
{
    switch (dkFenceWait(&s->fence, (int64_t)ns)) {
    case DkResult_Success: return NVN_SYNC_ALREADY_SIGNALED;
    case DkResult_Timeout: return NVN_SYNC_TIMEOUT_EXPIRED;
    default:               return NVN_SYNC_FAILED;
    }
}

/* gpu_sync_ahead: s counts as signalled whether the GPU got there or not.
   Its fence is kept for later if it did not. */
static void sync_ahead_answer(NvnSyncHost *s)
{
    if (dkFenceWait(&s->fence, 0) == DkResult_Success) {
        return;
    }
    if (g_sa_n == SA_FENCES) {
        sync_ahead_settle(); /* makes room */
    }
    g_sa_answers++;
    g_sa_fence[g_sa_n++] = s->fence;
}

/* The state of sync `slot` as an NVN wait result, waiting up to ns. ahead: the
   wait may be answered before the GPU passed the fence (gpu_sync_ahead). */
static uint32_t sync_poll(uint32_t slot, uint64_t ns, bool ahead)
{
    if (!slot || slot > NVN_MAX_SYNCS) {
        return NVN_SYNC_FAILED;
    }
    NvnSyncHost *const s = &g_nvn.syncs[slot - 1];
    enum { UNFENCED, FENCED, SIGNALLED, PRESENT }; /* NvnSyncHost.state */
    switch (__atomic_load_n(&s->state, __ATOMIC_ACQUIRE)) {
    case UNFENCED:
        ONCE("NVN: the game waits for a sync it never fenced: it is told that the sync is "
             "signalled (what NVN does there was not verified)");
        return NVN_SYNC_ALREADY_SIGNALED;
    case SIGNALLED: /* for good */
        return NVN_SYNC_ALREADY_SIGNALED;
    case PRESENT:
        /* A window texture's (gpu_present_wait = game): passed once its
           present has run. Presents run on this thread, so there is nothing
           to wait for here; nvn.c waits on the game thread. */
        return present_has_run(__atomic_load_n(&s->present_at, __ATOMIC_RELAXED))
                   ? NVN_SYNC_ALREADY_SIGNALED
                   : NVN_SYNC_TIMEOUT_EXPIRED;
    }
    if (ahead && g_sync_ahead && __atomic_load_n(&s->ahead, __ATOMIC_ACQUIRE) &&
        !sync_fence_queued(s)) {
        sync_ahead_answer(s);
        return NVN_SYNC_ALREADY_SIGNALED;
    }
    return sync_fence_wait(s, ns);
}

/* --- device reset, after the boot self-test ---------------------------------------- */

static void stall_queue_fini(void);
static void texel_fini(void);

/* The game has something open that lives on the device. */
static bool device_in_use(void)
{
    uint32_t used = 0;
    for (uint32_t i = 0; i < NVN_MAX_QUEUES; i++) {
        used |= g_nvn.queues[i].used;
    }
    for (uint32_t i = 0; i < NVN_MAX_WINDOWS; i++) {
        used |= g_nvn.wins[i].used;
    }
    for (uint32_t i = 0; i < NVN_MAX_POOLS && !used; i++) {
        used = g_nvn.pools[i].used || g_nvn.pools[i].state == 1;
    }
    return used != 0;
}

/* All shaders: their code, their own constants and the table over both. */
static void device_shaders_drop(void)
{
    sh_table_reset();
    while (g_ncode) {
        dkMemBlockDestroy(g_code[--g_ncode].mb);
    }
    g_code_cur = -1;
    while (g_c1_n) {
        dkMemBlockDestroy(g_c1[--g_c1_n]);
    }
    g_c1_used = 0;
    free(g_c1_map);
    g_c1_map = NULL;
}

/* The diagnostics' memory. The launcher main thread may still write a file
   from it (o2n_diagfile_busy): that memory is given up, not freed. */
static void device_diag_drop(void)
{
    block_free(&g_probe);
    block_free(&g_probe_grid);
    g_probe_armed = g_probe_grid_armed = g_probe_failed = false;
    block_free(&g_rb);
    if (g_rbc && !o2n_diagfile_busy(&g_rb_df)) {
        void *const heap = dkMemBlockGetCpuAddr(g_rbc); /* the runtime heap's, see rb_arm */
        dkMemBlockDestroy(g_rbc);
        free(heap);
    }
    g_rbc = NULL;
    g_rb_failed = g_rbc_failed = false;
    g_rb_state = 0;
    memset(g_rb_fenced, 0, sizeof(g_rb_fenced));
    if (!o2n_diagfile_busy(&g_hls.file)) {
        hls_free();
    }
    g_hls.heap = NULL;
    g_hls.block = NULL;
    g_hls.state = g_hls.state == HLS_WATCHING ? HLS_WATCHING : HLS_OVER;
}

/* Closes the device: the start-up self-test's, before the game makes its own.
   Every block and queue made on it goes, whatever keeps it, or the game would
   use freed memory. Fails, and changes nothing, while the game has a queue,
   window or pool. */
static uint32_t device_reset(void)
{
    if (!g_nvn.device_up) {
        return 0;
    }
    if (device_in_use()) {
        return k_fail;
    }
    g_ts_head = g_ts_tail = 0; /* reports not converted yet name the queues' fences */
    for (uint32_t i = 0; i < NVN_MAX_POOLS; i++) {
        g_nvn.pools[i].state = 0;
    }
    big_fini();
    o2n_nvn_vpool_device_reset();
    /* From here on the game's threads do without the device. */
    __atomic_store_n(&g_nvn.device_up, false, __ATOMIC_RELEASE);
    g_nvn_dummy.ok = false;

    device_shaders_drop();
    DkMemBlock *const shared[] = {&g_dummy_mem, &g_c0_ring, &g_support, &g_standin};
    for (uint32_t i = 0; i < sizeof(shared) / sizeof(shared[0]); i++) {
        block_free(shared[i]);
    }
    g_c0_cs_slot = 0;
    g_standin_tried = false;
    bisect_fini();
    ovl_fini();
    lscr_fini();
    strip_fini();
    if (g_load.started) { /* a second device: the game is past its start */
        g_load.failed = true;
        __atomic_store_n(&g_o2n_gfx.starting, false, __ATOMIC_RELAXED);
        o2n_start_reads_end(false);
    }
    stall_queue_fini();
    texel_fini();
    o2n_up_fini();
    device_diag_drop();

    O2N_INFO("NVN: the deko3d device goes; deko3d errors while it was there: %u", g_dk_errors);
    dkDeviceDestroy(g_nvn.dev);
    g_nvn.dev = NULL;
    return 0;
}

/* --- the dispatcher ------------------------------------------------------------- */

static uint32_t service_call(NvnCall *c);

/* Per call kind (NC_*), service thread only: calls, calls at the last stall
   report, and time. */
static uint64_t g_nc_calls[NC_OPS], g_nc_seen[NC_OPS], g_nc_ns[NC_OPS];
/* For the frame pacing summary. Calls that queued work had to run before,
   by kind (0: whatever is not an NVN call); what o2n_nvn_serve_early answered
   (sync waits) and made (pool ranges, textures) ahead of queued work; and sync
   waits that let later work run first (sync_wait_defer). */
static uint64_t g_post_waited[NC_OPS], g_post_early, g_post_early_made, g_post_deferred;

static const char *const k_nc_names[NC_OPS] = {
    [NC_DEVICE] = "device",
    [NC_DEVICE_RESET] = "device reset",
    [NC_GUARD_TEST] = "guard test",
    [NC_POOL_BLOCK] = "pool block",
    [NC_RANGE] = "pool range",
    [NC_QUEUE_INIT] = "queue init",
    [NC_QUEUE_FINI] = "queue finalize",
    [NC_QUEUE_FENCE] = "queue fence",
    [NC_QUEUE_WAIT] = "queue wait",
    [NC_QUEUE_FINISH] = "queue finish",
    [NC_SUBMIT] = "submit",
    [NC_PRESENT] = "present",
    [NC_SYNC_POLL] = "sync poll",
    [NC_SYNC_FINI] = "sync finalize",
    [NC_TEX_INIT] = "texture init",
    [NC_TEX_FINI] = "texture finalize",
    [NC_TEXELS] = "texels",
    [NC_SAMPLER_DESC] = "sampler descriptor",
    [NC_WIN_INIT] = "window init",
    [NC_WIN_FINI] = "window finalize",
    [NC_PROG_BLOCK] = "program block",
    [NC_PROG_FREE] = "program free",
    [NC_SHADER_SEEN] = "shader seen",
    [NC_SHADER_POOL] = "shader pool",
};
_Static_assert(NC_SYNC_FINI < NC_OPS, "service call counters");

/* --- frame pacing ------------------------------------------------------------ */

/* What limits the frame rate, and what a long frame was busy with.
     The GPU: on the queue that presents, every submit has a timestamp before
   its commands and one after them. They go to a ring of FP_RING frames, and a
   frame is read FP_LAG presents later, when the GPU is certainly done with
   it. A submit's GPU time runs from the end of what the GPU did before it to
   its own end; the sum over a frame is "GPU busy".
     The CPU: each present notes the totals of many counters (TOT_*); the
   difference of two frames' totals is what happened between them.
     Every FP_WINDOW frames a summary is logged, and frames of FP_HITCH_MS or
   more have lines of their own. The GPU's tick rate is not taken for known: a
   window has as many frame ends on the GPU as presents on the CPU, and their
   ratio gives it.
     With the diagnostics setting there are timestamps at each bind of render
   targets and each change to a compute shader as well, with the GPU's
   counters of shader runs, vertices and primitives. They split a frame's GPU
   time by what it was drawn into (o2n/passtime.h). A counter report makes the
   GPU flush its tiled cache (deko3d), so they cost what they measure: one
   frame in FP_CONTROL_EVERY goes without, and the summary has both figures.
   Without the setting the sets have their counts of draws, binds and shaders
   but no time. */
#define FP_RING 16u
#define FP_LAG 8u
/* A long frame's line of profile probes begins this many frames earlier. */
#define FP_PROBE_BACK 4u
_Static_assert(FP_PROBE_BACK < FP_RING - FP_LAG, "the ring still has the probes of the frames "
                                                 "before a long one");
/* Timestamps a frame has room for: 256 are enough for submits and early
   lists, not for the binds and compute shaders of a busy frame. In a frame
   that runs out, the rest is O2N_PT_LATE's. */
#define FP_MARKS 256u
#define FP_MARKS_DIAG 768u
#define FP_REPORTS (1u + O2N_PT_CTRS) /* of each mark: the timestamp and the counters */
#define FP_PASS_LINES 32u             /* sets and compute shaders in a summary */
#define FP_NTH_MAX 15u                /* binds of one shape in a frame told apart */
#define FP_NTH_SHAPES 48u             /* shapes counted for that */
#define FP_CONTROL_EVERY 16u
#define FP_NO_SET 0xFFu /* the set of a mark in a frame without pass timestamps */
#define FP_WINDOW 600u
#define FP_PARTIAL_MIN 60u /* o2n_nvn_window_flush: fewer frames are not summed up */
#define FP_HITCH_MS 100u
#define FP_HITCH_LINES 16u /* long frames told in a window */
/* SVCs of the game counted by number: ArbitrateLock and Unlock, the address
   waits under light events and job queues, and SleepThread for yields. */
#define FP_SVC_KINDS 5u
static const uint8_t k_fp_svc[FP_SVC_KINDS] = {0x1A, 0x1B, 0x34, 0x35, 0x0B};

/* What the GPU writes for a counter report. */
typedef struct {
    uint64_t value, ts;
} FpMark;

/* A block for such reports, GPU cached and CPU uncached. */
typedef struct {
    volatile FpMark *cpu;
    DkGpuAddr gpu;
} MarkBlock;

static bool marks_make(MarkBlock *b, uint32_t count)
{
    const uint32_t size = count * (uint32_t)sizeof(FpMark);
    DkMemBlockMaker maker;
    dkMemBlockMakerDefaults(&maker, g_nvn.dev, size);
    maker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
    DkMemBlock mem = memblock_create(&maker);
    if (!mem) {
        return false;
    }
    b->gpu = dkMemBlockGetGpuAddr(mem);
    b->cpu = dkMemBlockGetCpuAddr(mem);
    memset((void *)b->cpu, 0, size);
    return true;
}

/* A timestamp of 0 is one the GPU has not written yet. */
static void marks_clear(const MarkBlock *b, uint32_t first, uint32_t count)
{
    if (count) {
        memset((void *)(b->cpu + first), 0, count * sizeof(FpMark));
    }
}

static inline void mark_report(NvnQueueHost *q, const MarkBlock *b, DkCounter what, uint32_t at)
{
    dkCmdBufReportCounter(q->cb, what, b->gpu + (uint64_t)at * sizeof(FpMark));
}

/* The totals a present notes. Ticks are CPU ticks. */
enum {
    TOT_WAIT_GPU,  /* game threads in service calls that wait for the GPU or display, ticks */
    TOT_WAIT_RPC,  /* and in all others */
    TOT_FAULTS,    /* lazy-memory faults */
    TOT_BLOCKS,    /* GPU blocks made, and the ticks that took */
    TOT_BLOCK_TICKS,
    TOT_PAUSES,    /* reclaim pauses, and their ns */
    TOT_PAUSE_NS,
    TOT_URGENT,    /* urgent reclaim passes, and those a thread or a failed map waited for */
    TOT_URGENT_WAITED,
    TOT_ZBACK,     /* compressed chunks brought back, and the ns that took */
    TOT_ZBACK_NS,
    TOT_RELIEF,    /* starvation relief pauses (stall.c) */
    TOT_ACQUIRE,   /* the service thread's ticks waiting for a swapchain image, */
    TOT_QPRESENT,  /* in dkQueuePresentImage, */
    TOT_RINGWAIT,  /* for command memory, */
    TOT_PRING,     /* and the part of that in presents */
    TOT_RING,      /* command memory slices taken */
    TOT_ROMFS,     /* ticks reading the RomFS, and reads */
    TOT_ROMFS_READS,
    TOT_LIMIT,     /* ticks slept for fps_limit */
    TOT_SER_IDLE,  /* gpu_serialize: ticks waiting for queues without new work, */
    TOT_SER_SENT,  /* for those with some, */
    TOT_SER_IDLE_N, /* the number of both waits, */
    TOT_SER_SENT_N,
    TOT_SER_SKIPS, /* and queues left out */
    TOT_PCPU,      /* ticks the presenting thread ran, */
    TOT_SCPU,      /* and those of shown frames alone (gfx.h) */
    TOT_WIN_N,     /* gpu_present_wait = game: waits for a window texture, their ticks, */
    TOT_WIN_TICKS,
    TOT_PP_N,      /* presents that waited for an image while later work ran, their ticks */
    TOT_PP_TICKS,
    TOT_LOAD,      /* shader loads: ticks, those reading the pack, and loads */
    TOT_LOAD_READ,
    TOT_LOAD_N,
    TOT_CB_CMD,    /* the game's callbacks for command memory and for control memory, */
    TOT_CB_CTL,
    TOT_CB_TICKS,  /* and the ticks in them on all threads (o2n/nvn_cmd.h) */
    TOT_RECS,      /* recordings ended, and bytes of records */
    TOT_REC_BYTES,
    TOT_SVC_ALL,   /* SVCs of the game, and those of k_fp_svc */
    TOT_SVC,
    TOT_NC = TOT_SVC + FP_SVC_KINDS, /* the service's ns by call kind (g_nc_ns) */
    TOT_COUNT = TOT_NC + NC_OPS
};

/* The busiest game threads of the last CPU report (fp_cpu_log). Presents note
   their CPU time, for the lines of a long frame. */
enum { FP_FRAME_TOP = 8 };
static struct {
    Handle h;
    uint64_t id; /* the thread's */
} g_fp_top[FP_FRAME_TOP];

/* What a present notes of its frame. */
typedef struct {
    uint64_t no;   /* the presents before it */
    uint64_t tick; /* its present on the CPU, when all below was noted */
    uint64_t tot[TOT_COUNT];
    uint64_t topc[FP_FRAME_TOP]; /* ticks g_fp_top's threads ran, 0: not readable */
    uint32_t probe[O2N_PROBE_SLOTS]; /* the profile probes' hits so far */
    /* The longest since the present before: a service call, a memory callback,
       a request to a system service (o2n/ipc.h). Ticks. */
    uint64_t wait_max, cb_max, ipc_long;
    uint32_t ipc_handle, ipc_cmd;
    uint32_t marks;  /* its timestamps */
    uint32_t group;  /* the frames it ended for the present gate, 0: none */
    bool l2, cs, tb; /* gpu_barrier_l2, gpu_clear_skip, gpu_target_barrier were on */
    bool valid;      /* presented */
} FpFrame;

/* The frames read since the last summary. */
typedef struct {
    uint64_t first, frames;
    uint64_t cpu;     /* ticks from present to present */
    uint64_t hist[7]; /* frames by that time (fp_read) */
    O2nFrameHist ft;  /* frame times, for the 1% and 0.1% lows */
    uint64_t tot[TOT_COUNT];
    uint64_t scpu, scpu_n; /* TOT_SCPU of groups that have it, and those groups */
    uint64_t cb_max;
    uint64_t probe[O2N_PROBE_SLOTS];
    uint32_t probe_frames[O2N_PROBE_SLOTS]; /* frames with a hit */
    uint64_t busy;    /* GPU ticks */
    uint64_t late;    /* frames without readable timestamps */
    uint64_t untimed; /* submits without room for theirs */
    /* The busy ticks again, without [0] and with [1] pass timestamps. */
    uint64_t with_frames[2], with_busy[2];
    uint64_t gpu0, gpu1, tick0, tick1; /* first and last frame end on GPU and CPU */
    /* A frame's GPU end less its present, both in ns: how far the GPU is
       behind, if both clocks began at one time. Games do rely on that (one
       may subtract a CPU tick from a GPU report's time). */
    int64_t clk_min, clk_max;
    uint64_t clk_n;
    uint64_t binds, binds_untimed;
    uint64_t l2, l2_asked; /* barriers that flushed the L2 cache; that asked for it */
    uint64_t l2_frames, cs_frames, tb_frames; /* frames with those switches on */
    /* GPU ticks without timed work on the queue: before early lists (and
       the part of that in frames not shown), between the game's submits,
       and from one frame's end to the next one's start. */
    uint64_t gap_n, gap_split, gap_split_un, gap_submit, edge_n, gap_edge;
} FpWindow;

static struct {
    MarkBlock marks; /* FP_REPORTS x FP_RING x cap */
    uint32_t cap;    /* a frame's marks: FP_MARKS or FP_MARKS_DIAG */
    bool failed;     /* no memory for the block: no report */
    uint32_t q;      /* the slot of the queue that presents */
    uint64_t frame;  /* the frame being recorded */
    FpFrame f[FP_RING];
    uint64_t tpm; /* GPU ticks in a CPU millisecond, 0 before the first window's end */
    uint32_t hitches;
    /* Of each mark: O2N_PT_ kind, the set or shader whose work it ends, and
       for a submit's start where that came from. The last is for the gaps
       report only, not for what the game's resolution controller is told. */
    uint8_t kind[FP_RING][FP_MARKS_DIAG], shape[FP_RING][FP_MARKS_DIAG];
    uint8_t from[FP_RING][FP_MARKS_DIAG];
    bool open;       /* inside a timed submit */
    bool over;       /* it had no room for a bind's mark */
    uint32_t cur;    /* the entry of pt that work goes to now: rt_cur or a compute shader */
    uint32_t rt_cur; /* the bound targets' entry */
    O2nPassTable pt;
    /* This frame's binds of each shape, for O2nPassShape.nth. */
    struct {
        uint64_t frame;
        uint32_t used;
        O2nPassShape shape[FP_NTH_SHAPES];
        uint8_t n[FP_NTH_SHAPES];
    } nth;
    uint64_t gap_r, gap_end; /* the frame the gaps were last read in, and its GPU end */
    FpWindow w;
} g_fp;

static FpFrame *fp_cur(void)
{
    return &g_fp.f[g_fp.frame % FP_RING];
}

/* The frame's turn to go without pass timestamps. */
static bool fp_control_slot(uint64_t frame)
{
    return (frame + 1) % FP_CONTROL_EVERY == 0;
}

static bool fp_control(uint64_t frame)
{
    return fp_control_slot(frame) || !g_o2n_gfx.diagnostics;
}

/* Is q the queue that presents, with a report under way? */
static bool fp_queue(const NvnQueueHost *q)
{
    return g_fp.marks.cpu && g_fp.q == (uint32_t)(q - g_nvn.queues) + 1;
}

/* Entries of the pass table used before this frame have no mark in the ring
   any more. */
static uint64_t fp_keep_after(void)
{
    return g_fp.frame > FP_RING ? g_fp.frame - FP_RING : 0;
}

/* Whether a mark of this kind has its place in frame f, and is one to make: a
   start and a bind leave room for the submit's end, and nothing is marked
   between a submit without a start and the next. */
static bool fp_mark_place(const FpFrame *f, uint32_t kind)
{
    const uint32_t after = f->marks + (kind == O2N_PT_SUBMIT_END ? 1 : 2);
    const bool room = after <= g_fp.cap;
    if (kind == O2N_PT_SUBMIT_START) {
        /* The submit before may still be open, if deko3d failed in it. */
        g_fp.open = room;
        g_fp.over = false;
        g_fp.w.untimed += !room;
        return room;
    }
    const bool was_open = g_fp.open;
    if (was_open && room && kind == O2N_PT_SUBMIT_END) {
        g_fp.open = false;
    }
    if (was_open && !room && kind == O2N_PT_BIND) {
        /* From here to the end of the submit the work is of several sets. */
        g_fp.over = true;
    }
    return was_open && room;
}

/* A timestamp on the queue that presents: a submit's start or end, or a bind
   within. False without one. */
static bool fp_mark(NvnQueueHost *q, uint32_t kind)
{
    static const DkCounter k_counters[O2N_PT_CTRS] = {
        [O2N_PT_CTR_CLIP_OUT] = DkCounter_ClipperOutputPrimitives,
        [O2N_PT_CTR_CLIP_IN] = DkCounter_ClipperInputPrimitives,
        [O2N_PT_CTR_PRIMS] = DkCounter_InputPrimitives,
        [O2N_PT_CTR_VERTS] = DkCounter_InputVertices,
        [O2N_PT_CTR_FS] = DkCounter_FragmentShaderInvocations,
        [O2N_PT_CTR_VS] = DkCounter_VertexShaderInvocations,
    };
    if (!g_o2n_gfx.frame_timestamps || !fp_queue(q) || !fp_mark_place(fp_cur(), kind)) {
        return false;
    }
    const uint32_t slot = (uint32_t)(g_fp.frame % FP_RING), k = fp_cur()->marks++;
    const uint32_t at = slot * g_fp.cap + k;
    const bool counters = !fp_control(g_fp.frame);
    uint32_t set = FP_NO_SET;
    if (counters) {
        set = g_fp.over ? O2N_PT_LATE : g_fp.cur;
    }
    g_fp.shape[slot][k] = (uint8_t)set;
    g_fp.kind[slot][k] = (uint8_t)kind;
    g_fp.from[slot][k] =
        (uint8_t)(O2N_PT_FROM_SUBMIT | (q->rs.unshown ? O2N_PT_FROM_UNSHOWN : 0));
    g_fp.pt.e[g_fp.cur].last = g_fp.frame; /* named in the ring: not to be reused */
    mark_report(q, &g_fp.marks, DkCounter_Timestamp, at);
    for (uint32_t c = 0; counters && c < O2N_PT_CTRS; c++) {
        mark_report(q, &g_fp.marks, k_counters[c], (c + 1) * FP_RING * g_fp.cap + at);
    }
    return true;
}

/* Where the submit start just marked came from (O2N_PT_FROM_*). */
static void fp_mark_from(uint8_t from)
{
    const uint32_t n = fp_cur()->marks;
    if (n) {
        uint8_t *last = &g_fp.from[g_fp.frame % FP_RING][n - 1];
        *last = (uint8_t)((*last & O2N_PT_FROM_UNSHOWN) | from);
    }
}

/* Ends the timed part of a submit at an early list, unless there is no room
   for the next part's marks as well. */
static bool fp_split_end(NvnQueueHost *q)
{
    return fp_queue(q) && g_fp.open && fp_cur()->marks + 4 <= g_fp.cap &&
           fp_mark(q, O2N_PT_SUBMIT_END);
}

/* Nobody reads the pass table: no summary (info lines are off) and no pass
   timestamps. Then draws, dispatches and binds are not entered in it, which
   saves the service thread the time. */
static bool fp_unread(void)
{
    return (__atomic_load_n(&g_rx.bits, __ATOMIC_RELAXED) & (RX_DIAG | RX_FR)) == 0;
}

/* How often this frame has bound targets of that shape already: passes that
   draw into targets of one shape get an entry each. */
static uint32_t fp_nth(const O2nPassShape *shape)
{
    if (g_fp.nth.frame != g_fp.frame) {
        g_fp.nth.frame = g_fp.frame;
        g_fp.nth.used = 0;
    }
    for (uint32_t i = 0; i < g_fp.nth.used; i++) {
        if (memcmp(&g_fp.nth.shape[i], shape, sizeof(*shape)) == 0) {
            const uint32_t before = g_fp.nth.n[i]++;
            return before < FP_NTH_MAX ? before : FP_NTH_MAX;
        }
    }
    if (g_fp.nth.used < FP_NTH_SHAPES) {
        g_fp.nth.shape[g_fp.nth.used] = *shape;
        g_fp.nth.n[g_fp.nth.used++] = 1;
    }
    return 0;
}

/* The replay bound render targets on q: the work before was of others. */
static void fp_bind(NvnQueueHost *q, const RecRenderTargets *r, uint32_t n, bool has_depth)
{
    const bool ours = fp_queue(q);
    if (!ours) {
        return;
    }
    g_fp.w.binds++;
    ds_mark(q, O2N_DT_NONE, DS_MID);
    if (g_fp.open && !fp_control(g_fp.frame)) {
        g_fp.w.binds_untimed += !fp_mark(q, O2N_PT_BIND);
    }
    if (fp_unread()) {
        return;
    }
    const NvnTexHost *colour = n ? nvn_tex_host(r->color[0].tex) : NULL;
    const NvnTexHost *depth = has_depth ? nvn_tex_host(r->depth.tex) : NULL;
    O2nPassShape shape = {.w = g_rt_w,
                          .h = g_rt_h,
                          .cfmt = colour ? colour->format : 0,
                          .dfmt = depth ? depth->format : 0,
                          .ncolor = n};
    shape.nth = fp_nth(&shape);
    const uint32_t e = o2n_pt_find(&g_fp.pt, &shape, g_fp.frame, fp_keep_after());
    g_fp.cur = g_fp.rt_cur = e;
    g_fp.pt.e[e].binds++;
}

/* Work goes to entry e from here on; what came before is ended by a mark. */
static void fp_switch(NvnQueueHost *q, uint32_t e)
{
    if (e != g_fp.cur) {
        if (g_fp.open && !fp_control(g_fp.frame)) {
            (void)fp_mark(q, O2N_PT_BIND);
        }
        g_fp.cur = e;
    }
}

static void ds_draw(NvnQueueHost *q, uint64_t vs, uint64_t ps);
static void ds_dispatch(NvnQueueHost *q, uint64_t key);

/* A dispatch on q of the shader with that key (0: not known). A compute shader
   has an entry as render targets do, for the dispatches up to the next draw,
   bind or other compute shader. */
static void fp_dispatch(NvnQueueHost *q, uint64_t key, const uint32_t groups[3])
{
    const bool counted = fp_queue(q) && !fp_unread();
    if (!counted) {
        return;
    }
    const O2nPassShape shape = {.cs = key ? key : 1};
    fp_switch(q, o2n_pt_find(&g_fp.pt, &shape, g_fp.frame, fp_keep_after()));
    ds_dispatch(q, shape.cs);
    o2n_pt_dispatch(&g_fp.pt, g_fp.cur, (uint64_t)groups[0] * groups[1] * groups[2]);
}

/* The key of the bound program's shader for graphics stage st, 0 if none. */
static uint64_t fp_stage_key(const NvnQueueHost *q, uint32_t st)
{
    const NvnProgHost *p = nvn_prog_host(q->rs.prog.gfx[st]);
    if (!p || p->state != 1) {
        return 0;
    }
    for (uint32_t i = p->n; i-- > 0;) {
        if (p->sh[i] && p->sh[i]->dk_stage == st) {
            return p->sh[i]->key;
        }
    }
    return 0;
}

static inline uint32_t fp_round(float f)
{
    return f > 0.0f ? (uint32_t)(f + 0.5f) : 0;
}

/* A draw about to be recorded on q, with the shaders draw_ready found. */
static void fp_draw(NvnQueueHost *q)
{
    if (!fp_queue(q) || fp_unread()) {
        return;
    }
    const NvnReplayState *rs = &q->rs;
    fp_switch(q, g_fp.rt_cur);
    ds_draw(q, rs->prog.key_vs, rs->prog.key_ps);
    o2n_pt_draw(&g_fp.pt, g_fp.cur, rs->prog.key_ps);
    o2n_pt_draw_vs(&g_fp.pt, g_fp.cur, rs->prog.key_vs);
    const DkViewport *const vp = &rs->view.port[0];
    o2n_pt_draw_vp(&g_fp.pt, g_fp.cur, fp_round(vp->width), fp_round(vp->height));
}

/* A barrier with these NVN bits on q, or a dispatch. */
static void fp_count(const NvnQueueHost *q, bool barrier, uint32_t bits)
{
    O2nPassEnt *const e = fp_queue(q) ? &g_fp.pt.e[g_fp.cur] : NULL;
    if (!e) {
        return;
    }
    e->barriers += barrier;
    e->dispatches += !barrier;
    if (!barrier) {
        return;
    }
    const bool asked = (bits & NVN_BARRIER_INVALIDATE_L2_CACHE) != 0;
    const bool added =
        g_barrier_l2 && (bits & (NVN_BARRIER_INVALIDATE_TEXTURE | NVN_BARRIER_INVALIDATE_SHADER));
    g_fp.w.l2_asked += asked;
    g_fp.w.l2 += asked || added;
}

/* A clear or a copy about to be recorded on q. A clear is work of the bound
   targets, as a draw is; a copy stays with what its GPU time is charged to. */
static void fp_note(NvnQueueHost *q, bool copy)
{
    const bool ours = fp_queue(q);
    if (!ours) {
        return;
    }
    ds_mark(q, O2N_DT_NONE, DS_MID); /* the draw before ends here */
    if (copy) {
        g_fp.pt.e[g_fp.cur].copies++;
    } else {
        fp_switch(q, g_fp.rt_cur);
        g_fp.pt.e[g_fp.cur].clears++;
    }
}

/* For the lines below: a value as the printf argument of %lu, one in tenths
   as those of %lu.%lu, one in hundredths as those of %lu.%02lu. The last two
   evaluate v twice. */
#define UL(v) ((unsigned long)(v))
#define TENTHS(v) UL((v) / 10), UL((v) % 10)
#define HUNDREDTHS(v) UL((v) / 100), UL((v) % 100)

/* CPU ticks or ns summed over n frames, in tenths of a millisecond a frame. */
static uint64_t ns_ms10(uint64_t ns, uint64_t n)
{
    return ns / n / 100000u;
}

static uint64_t ms10(uint64_t ticks, uint64_t n)
{
    return ns_ms10(armTicksToNs(ticks), n);
}

static uint64_t fp_ms(uint64_t ticks)
{
    return armTicksToNs(ticks) / 1000000u;
}

/* What a running total grew by since the last call for it. */
static uint64_t grown(uint64_t *last, uint64_t now)
{
    const uint64_t by = now - *last;
    *last = now;
    return by;
}

static uint64_t grown_at(uint64_t *last, const uint64_t *total)
{
    return grown(last, __atomic_load_n(total, __ATOMIC_RELAXED));
}

/* GPU ticks in tenths of a millisecond; in tenths of 1000 ticks as long as no
   window has given the rate. */
static uint64_t fp_gpu_x10(uint64_t ticks)
{
    return g_fp.tpm ? ticks * 10 / g_fp.tpm : ticks / 100;
}

/* GPU ticks over n frames, in hundredths of a millisecond a frame. */
static uint64_t gpu_ms100(uint64_t ticks, uint64_t n)
{
    return ticks * 100 / n / (g_fp.tpm ? g_fp.tpm : 1);
}

/* In microseconds, 0 as long as the rate is not known. */
static uint64_t fp_gpu_us(uint64_t ticks)
{
    return g_fp.tpm ? ticks * 1000u / g_fp.tpm : 0;
}

/* A line put together from parts. What does not fit is cut off. */
typedef struct {
    char *s;
    size_t size, len;
} Text;

static Text text_in(char *buf, size_t size)
{
    buf[0] = 0;
    return (Text){buf, size, 0};
}

static __attribute__((format(printf, 2, 3))) void text_add(Text *t, const char *fmt, ...)
{
    if (t->len + 1 >= t->size) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(t->s + t->len, t->size - t->len, fmt, ap);
    va_end(ap);
    if (n > 0) {
        t->len += (size_t)n;
        t->len = t->len < t->size ? t->len : t->size - 1;
    }
}

/* Is there room for a part of up to n characters? */
static bool text_room(const Text *t, size_t n)
{
    return t->len + n < t->size;
}

static const char *fp_op_name(uint32_t op)
{
    return op < NC_OPS && k_nc_names[op] ? k_nc_names[op] : "none";
}

/* The n call kinds with the most service time in ns[], most first, NC_OPS
   where there is none. Presents and sync polls are left out: they have their
   own figures. */
static void fp_top_ops(const uint64_t ns[NC_OPS], uint32_t *top, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        top[i] = NC_OPS;
    }
    for (uint32_t op = 0; op < NC_OPS; op++) {
        if (op == NC_PRESENT || op == NC_SYNC_POLL || !ns[op]) {
            continue;
        }
        uint32_t at = n;
        while (at > 0 && (top[at - 1] == NC_OPS || ns[op] > ns[top[at - 1]])) {
            at--;
            if (at + 1 < n) {
                top[at + 1] = top[at];
            }
        }
        if (at < n) {
            top[at] = op;
        }
    }
}

/* What a site of WriteTexels or ReadTexels did in a window. */
typedef struct {
    const NvnTexelSite *site;
    uint64_t calls, texels, ns;
} TexelUse;

static void fp_texel_site_line(const TexelUse *u, uint64_t frames)
{
    static const char *const k_how[] = {"linear, a CPU copy", "block-linear, a GPU copy waited for",
                                        "block-linear, read on the CPU"};
    const NvnTexelSite *const e = u->site;
    const uint32_t how = e->kind >> 1;
    const uint64_t us = frames ? u->ns / frames / 1000u : 0;
    const uint64_t c100 = frames ? u->calls * 100 / frames : 0;
    char from[48];
    o2n_gate_describe(e->lr, from, sizeof(from));
    O2N_INFO("frame pacing:   %lu calls (%lu.%02lu a frame) with %lu texels, %lu.%03lu ms a "
             "frame: %s %s texture %u (%ux%u, format 0x%x), %s; the last region was %ux%u; %lu "
             "calls since the start",
             UL(u->calls), HUNDREDTHS(c100), UL(u->texels), UL(us / 1000), UL(us % 1000), from,
             e->kind & 1 ? "reads" : "writes", e->slot, e->width, e->height, e->format,
             k_how[how <= 2 ? how : 0], e->rw, e->rh,
             UL(__atomic_load_n(&e->calls_all, __ATOMIC_RELAXED)));
}

/* The game's calls to WriteTexels and ReadTexels by where they come from
   (nvn_priv.h NvnTexelSite): the busiest six of the window, and the counts
   start again.
     A site without a call in the window makes room, or the uploads of one
   loading screen would fill the table for good. A game thread that finds the
   site at that moment may be counted wrong, which is fine here. */
static void fp_texel_sites_log(uint64_t frames)
{
    enum { LINES = 6 };
    TexelUse top[LINES]; /* most calls first */
    uint32_t used = 0;
    for (NvnTexelSite *e = g_nvn_texel_sites; e < g_nvn_texel_sites + NVN_TEXEL_SITES; e++) {
        uint32_t ready = 2;
        if (__atomic_load_n(&e->state, __ATOMIC_ACQUIRE) != ready) {
            continue; /* free, or being filled in */
        }
        TexelUse u = {.site = e, .calls = __atomic_exchange_n(&e->calls, 0, __ATOMIC_RELAXED)};
        if (!u.calls) {
            __atomic_compare_exchange_n(&e->state, &ready, 0, false, __ATOMIC_ACQ_REL,
                                        __ATOMIC_RELAXED);
            continue;
        }
        u.texels = __atomic_exchange_n(&e->texels, 0, __ATOMIC_RELAXED);
        u.ns = __atomic_exchange_n(&e->ns, 0, __ATOMIC_RELAXED);
        uint32_t at = used < LINES ? used : LINES;
        used++;
        while (at && top[at - 1].calls < u.calls) {
            if (at < LINES) {
                top[at] = top[at - 1];
            }
            at--;
        }
        if (at < LINES) {
            top[at] = u;
        }
    }
    const uint64_t full = __atomic_exchange_n(&g_nvn_texel_sites_full, 0, __ATOMIC_RELAXED);
    if (used || full) {
        O2N_INFO("frame pacing: WriteTexels and ReadTexels were called from %u place(s)%s; those "
                 "with the most calls:",
                 used, full ? ", and from more that the table had no room for" : "");
    }
    for (uint32_t i = 0; i < used && i < LINES; i++) {
        fp_texel_site_line(&top[i], frames);
    }
}

/* The name of entry i of the pass table. */
static void fp_pass_name(uint32_t i, char *name, size_t size)
{
    const O2nPassEnt *const e = &g_fp.pt.e[i];
    const O2nPassShape *const s = &e->shape;
    Text t = text_in(name, size);
    if (i == O2N_PT_NONE) {
        text_add(&t, "before the first render-target bind");
    } else if (i == O2N_PT_OTHER) {
        text_add(&t, "sets that found no entry (%u kept)", O2N_PT_SHAPES - O2N_PT_FIRST);
    } else if (i == O2N_PT_LATE) {
        text_add(&t, "whatever came after a frame's last timestamp");
    } else if (s->cs) {
        text_add(&t, "compute shader %016lx", UL(s->cs));
    } else {
        /* Targets the game makes anew at each resolution step share an entry:
           the sizes they had since the last summary, once there were two. */
        const Size2 lo = {e->sz_min_w, e->sz_min_h}, hi = {e->sz_max_w, e->sz_max_h};
        const bool several = hi.w && (lo.w != hi.w || lo.h != hi.h);
        if (several) {
            text_add(&t, "%ux%u..%ux%u", lo.w, lo.h, hi.w, hi.h);
        } else {
            text_add(&t, "%ux%u", s->w, s->h);
        }
        if (s->ncolor) {
            text_add(&t, " %u colour (0x%x)%s", s->ncolor, s->cfmt, s->dfmt ? " + depth" : "");
        } else {
            text_add(&t, " depth only (0x%x)", s->dfmt);
        }
        text_add(&t, " #%u", s->nth + 1);
    }
}

/* draw_timing (o2n/passtime.h): GPU time by draw. One frame in DS_EVERY has a
   timestamp and the vertex and pixel shader counters before each draw on the
   queue that presents, and wherever else the work changes. The tiled cache
   flush of each report makes that frame slower than others: the summary says
   how long it was. */
#define DS_EVERY 150u
#define DS_MARKS 4096u                /* in one frame at most */
#define DS_REPORTS (1u + O2N_DT_CTRS) /* at each mark */
enum { DS_LINES = 24, DS_PASS_LINES = 16 }; /* a summary's lines of draws and of passes */

static struct {
    MarkBlock marks; /* DS_REPORTS x DS_MARKS */
    bool failed;
    bool active;  /* the frame being recorded is timed */
    bool open;    /* inside one of its submits */
    bool full;    /* it has no room left: the draws to come are not timed */
    bool pending; /* a frame is waiting to be read */
    uint64_t frame;
    uint32_t n;             /* its marks: */
    uint16_t ent[DS_MARKS]; /* the draw entry whose work starts there */
    bool start[DS_MARKS];   /* a submit's start */
    uint64_t dropped;       /* frames given up, as the GPU took too long */
    uint64_t marks_read;    /* marks of the frames in dt */
    O2nDrawTable dt;
} g_ds;

/* In a timed frame: work of entry ent starts here (O2N_DT_NONE: no draw's).
   Two marks stay free for the submit's end; the last one before them ends the
   draw it follows, and nothing after it is timed. */
static void ds_mark(NvnQueueHost *q, uint16_t ent, int kind)
{
    static const struct {
        uint8_t report, counter;
    } k_reports[] = {
        {0, DkCounter_Timestamp},
        {1 + O2N_DT_CTR_VS, DkCounter_VertexShaderInvocations},
        {1 + O2N_DT_CTR_FS, DkCounter_FragmentShaderInvocations},
    };
    const bool starts = kind == DS_START;
    if (!g_ds.active || !(starts || g_ds.open) || !fp_queue(q)) {
        return;
    }
    if (kind != DS_END) {
        const bool last = !g_ds.full && g_ds.n + 3 > DS_MARKS;
        g_ds.full |= last;
        if (g_ds.full && (starts || !last)) {
            return;
        }
        ent = last ? O2N_DT_NONE : ent;
    }
    g_ds.open = kind != DS_END;
    const uint32_t k = g_ds.n++;
    g_ds.start[k] = starts;
    g_ds.ent[k] = ent;
    for (uint32_t i = 0; i < sizeof(k_reports) / sizeof(k_reports[0]); i++) {
        mark_report(q, &g_ds.marks, (DkCounter)k_reports[i].counter,
                    k_reports[i].report * DS_MARKS + k);
    }
}

/* A draw with these shaders is next. */
static void ds_draw(NvnQueueHost *q, uint64_t vs, uint64_t ps)
{
    const bool room = g_ds.open && !g_ds.full;
    g_ds.dt.lost += g_ds.active && !room;
    if (!g_ds.active || !room) {
        return;
    }
    const uint16_t e = o2n_dt_find(&g_ds.dt, (uint8_t)g_fp.rt_cur, vs, ps, g_fp.frame);
    g_ds.dt.lost += e == O2N_DT_NONE;
    ds_mark(q, e, DS_MID); /* also without an entry: it ends the draw before */
}

/* A dispatch is next: a draw of the shader in fp_dispatch's entry. */
static void ds_dispatch(NvnQueueHost *q, uint64_t key)
{
    const bool timed = g_ds.active && g_ds.open && !g_ds.full;
    ds_mark(q, timed ? o2n_dt_find(&g_ds.dt, (uint8_t)g_fp.cur, 0, key, g_fp.frame) : O2N_DT_NONE,
            DS_MID);
}

/* The block for a timed frame's marks, at the first one. */
static bool ds_ready(void)
{
    if (g_ds.marks.cpu) {
        return true;
    }
    if (!marks_make(&g_ds.marks, DS_REPORTS * DS_MARKS)) {
        O2N_ERR("NVN: draw timing is off, as it got no memory block for its timestamps");
        g_ds.failed = true;
        return false;
    }
    O2N_INFO("NVN: draw timing is on: each draw of one frame in %u gets a timestamp (%u marks "
             "at most), and the frame pacing summaries list those with the most GPU time",
             DS_EVERY, DS_MARKS);
    o2n_dt_init(&g_ds.dt);
    return true;
}

/* Frame g_fp.frame starts: is it one to time? Not in the control slot, whose
   GPU time stands for a frame without reports; the diagnostics setting is not
   needed. */
static void ds_begin(void)
{
    const uint64_t frame = g_fp.frame;
    const bool turn = frame % DS_EVERY == DS_EVERY / 2 && !fp_control_slot(frame);
    const bool can = g_o2n_gfx.draw_timing && !g_ds.pending && !g_ds.failed;
    g_ds.active = turn && can && ds_ready();
    if (g_ds.active) {
        marks_clear(&g_ds.marks, 0, DS_REPORTS * DS_MARKS);
        g_ds.pending = true;
        g_ds.frame = frame;
        g_ds.open = g_ds.full = false;
        g_ds.n = 0;
    }
}

/* At each present: adds up the timed frame when the GPU is done with it, or
   gives it up. */
static void ds_read(void)
{
    static uint64_t ts[DS_MARKS], values[O2N_DT_CTRS][DS_MARKS];
    const uint64_t *counters[O2N_DT_CTRS];
    const uint64_t age = g_ds.pending ? g_fp.frame - g_ds.frame : 0;
    if (age < FP_LAG) {
        return;
    }
    const uint32_t n = g_ds.n;
    const volatile FpMark *m = g_ds.marks.cpu;
    for (uint32_t i = 0; i < n; i++) {
        ts[i] = m[i].ts;
    }
    for (uint32_t c = 0; c < O2N_DT_CTRS; c++) {
        m += DS_MARKS; /* the reports of one counter after another */
        for (uint32_t i = 0; i < n; i++) {
            values[c][i] = m[i].value;
        }
        counters[c] = values[c];
    }
    uint64_t busy;
    if (o2n_dt_charge(&g_ds.dt, ts, g_ds.ent, g_ds.start, n, counters, &busy)) {
        g_ds.marks_read += n;
        g_ds.pending = false;
    } else if (age > FP_RING) {
        g_ds.dropped++;
        g_ds.pending = false;
    }
}

/* The draws that took the most GPU time, then the passes: one with many pairs
   of shaders (a G-buffer) is spread over many draw lines. */
static void ds_log(void)
{
    const bool on = g_o2n_gfx.draw_timing && !g_ds.failed;
    if (!on) {
        return;
    }
    O2nDrawTable *const t = &g_ds.dt;
    const uint64_t nf = t->frames;
    if (!nf) {
        O2N_INFO("frame pacing: GPU time by draw: no frame was timed and read since the last "
                 "summary (%lu dropped so far)",
                 UL(g_ds.dropped));
        return;
    }
    O2N_INFO_LONG("frame pacing: GPU time by draw (draw_timing), most first, from %lu frames with "
                  "a timestamp at each draw. They had %lu marks each, which slow them: the GPU "
                  "was busy for %lu.%02lu ms a frame. %lu draws were not timed; dropped so far: "
                  "%lu frames",
                  UL(nf), UL(g_ds.marks_read / nf), HUNDREDTHS(gpu_ms100(t->busy, nf)), UL(t->lost),
                  UL(g_ds.dropped));
    char name[72];
    uint16_t order[DS_LINES];
    const uint32_t draws = o2n_dt_order(t, order, DS_LINES);
    for (uint32_t i = 0; i < draws; i++) {
        const O2nDrawEnt *const e = &t->e[order[i]];
        const uint64_t part = t->busy ? e->ticks * 100 / t->busy : 0;
        fp_pass_name(e->pass, name, sizeof(name));
        O2N_INFO("frame pacing:   %lu.%02lu ms a frame (%lu%%) for %lu.%lu draws in %s, vs %016lx "
                 "ps %016lx, with %luk vertex and %luk pixel shader invocations a frame",
                 HUNDREDTHS(gpu_ms100(e->ticks, nf)), UL(part), TENTHS(e->draws * 10 / nf), name,
                 UL(e->vs), UL(e->ps), UL(e->ctr[O2N_DT_CTR_VS] / nf / 1000),
                 UL(e->ctr[O2N_DT_CTR_FS] / nf / 1000));
    }
    static O2nDrawPassSum passes[256];
    uint64_t in_draws = 0;
    const uint32_t np = o2n_dt_by_pass(t, passes, &in_draws);
    const uint64_t rest = t->busy > in_draws ? t->busy - in_draws : 0;
    O2N_INFO("frame pacing: GPU time by pass in the same frames, most first: all draws of a pass, "
             "or a compute shader's dispatches as its draws. Clears, copies and other work took "
             "%lu.%02lu ms a frame",
             HUNDREDTHS(gpu_ms100(rest, nf)));
    for (uint32_t i = 0; i < np && i < DS_PASS_LINES; i++) {
        const O2nDrawPassSum *p = &passes[i];
        fp_pass_name(p->pass, name, sizeof(name));
        O2N_INFO("frame pacing:   %s took %lu.%02lu ms a frame (%lu%%) for %lu.%lu draws by %u "
                 "shader pairs, which ran %luk times a frame for vertices and %luk times for "
                 "pixels",
                 name, HUNDREDTHS(gpu_ms100(p->ticks, nf)),
                 UL(t->busy ? p->ticks * 100 / t->busy : 0), TENTHS(p->draws * 10 / nf),
                 p->entries, UL(p->ctr[O2N_DT_CTR_VS] / nf / 1000),
                 UL(p->ctr[O2N_DT_CTR_FS] / nf / 1000));
    }
    o2n_dt_reset(t, fp_keep_after());
    g_ds.marks_read = 0;
}

/* --- compute on the queues that do not present ---------------------------- */

/* Dispatches on the game's other queues (a particle simulation, say), in the
   frames that have pass timestamps: one timestamp before each and one behind
   a barrier that waits for it. The queue that presents may run between the
   two, how much is not known, so a span is the most the dispatch can have
   taken. The big-scratch queue is made for compute alone and cannot do these
   reports, which are the 3D engine's: its dispatches are just counted. */
#define OQ_DISPATCHES 64u /* timed in a frame */
#define OQ_KEYS 12u       /* pairs of shader and queue told apart in a summary */
#define OQ_MARKS (OQ_DISPATCHES * 2u) /* a frame's: start and end of each */
_Static_assert(FP_RING * OQ_MARKS * sizeof(FpMark) % DK_MEMBLOCK_ALIGNMENT == 0, "oq block size");

typedef struct {
    uint64_t key;
    uint8_t qn; /* the queue, from 1 */
} OqWhat;

static struct {
    MarkBlock marks;
    bool failed;
    struct {
        uint64_t frame; /* + 1, 0: none */
        uint32_t n;
        OqWhat what[OQ_DISPATCHES];
    } f[FP_RING];
    struct {
        OqWhat what;
        uint64_t ticks, max, n;
    } e[OQ_KEYS];
    /* Since the last summary: frames read, the spans of all dispatches timed
       and of those e had no room for, dispatches timed, not timed, and on the
       big-scratch queue. */
    uint64_t frames, ticks, other, dispatches, untimed, big;
} g_oq;

/* Before a dispatch on q. True: it is timed, and oq_end must follow it. */
static bool oq_start(NvnQueueHost *q, uint64_t key)
{
    if (!g_fp.marks.cpu || g_oq.failed || fp_queue(q) || fp_control(g_fp.frame)) {
        return false;
    }
    if (!g_oq.marks.cpu) {
        if (!marks_make(&g_oq.marks, FP_RING * OQ_MARKS)) {
            O2N_ERR("NVN: compute timing on the other queues is off, as it got no memory block for "
                    "its timestamps");
            g_oq.failed = true;
            return false;
        }
        O2N_INFO("NVN: compute timing: in the frames with pass timestamps, up to %u dispatches on "
                 "queues that do not present are timed too, each by itself (listed in the frame "
                 "pacing summary)",
                 OQ_DISPATCHES);
    }
    const uint32_t slot = (uint32_t)(g_fp.frame % FP_RING);
    if (g_oq.f[slot].frame != g_fp.frame + 1) {
        /* What it held was read, FP_LAG frames after it was written. */
        g_oq.f[slot].frame = g_fp.frame + 1;
        g_oq.f[slot].n = 0;
        marks_clear(&g_oq.marks, slot * OQ_MARKS, OQ_MARKS);
    }
    const uint32_t k = g_oq.f[slot].n;
    if (k == OQ_DISPATCHES) {
        g_oq.untimed++;
        return false;
    }
    g_oq.f[slot].what[k] = (OqWhat){key, (uint8_t)(q - g_nvn.queues + 1)};
    mark_report(q, &g_oq.marks, DkCounter_Timestamp, slot * OQ_MARKS + 2 * k);
    return true;
}

static void oq_end(NvnQueueHost *q)
{
    const uint32_t slot = (uint32_t)(g_fp.frame % FP_RING), k = g_oq.f[slot].n++;
    dkCmdBufBarrier(q->cb, DkBarrier_Primitives, 0); /* until the dispatch is done */
    mark_report(q, &g_oq.marks, DkCounter_Timestamp, slot * OQ_MARKS + 2 * k + 1);
}

/* A dispatch went to the big-scratch queue. */
static void oq_big(void)
{
    g_oq.big += g_fp.marks.cpu && !fp_control(g_fp.frame);
}

static void oq_add(OqWhat what, uint64_t ticks)
{
    g_oq.dispatches++;
    g_oq.ticks += ticks;
    for (uint32_t i = 0; i < OQ_KEYS; i++) {
        if (!g_oq.e[i].n) {
            g_oq.e[i].what = what;
        } else if (g_oq.e[i].what.key != what.key || g_oq.e[i].what.qn != what.qn) {
            continue;
        }
        g_oq.e[i].n++;
        g_oq.e[i].ticks += ticks;
        g_oq.e[i].max = ticks > g_oq.e[i].max ? ticks : g_oq.e[i].max;
        return;
    }
    g_oq.other += ticks;
}

/* Reads frame r, FP_LAG frames later. */
static void oq_read(uint64_t r)
{
    if (!g_fp.marks.cpu || fp_control(r)) {
        return;
    }
    g_oq.frames++;
    const uint32_t slot = (uint32_t)(r % FP_RING);
    if (!g_oq.marks.cpu || g_oq.f[slot].frame != r + 1) {
        return;
    }
    const volatile FpMark *m = g_oq.marks.cpu + slot * OQ_MARKS;
    for (uint32_t i = 0; i < g_oq.f[slot].n; i++, m += 2) {
        const uint64_t start = m[0].ts, end = m[1].ts;
        if (start && end >= start) {
            oq_add(g_oq.f[slot].what[i], end - start);
        } else {
            g_oq.untimed++;
        }
    }
}

static void oq_log(void)
{
    const uint64_t nf = g_oq.frames ? g_oq.frames : 1;
    if (g_oq.dispatches || g_oq.untimed || g_oq.big) {
        O2N_INFO_LONG("frame pacing: compute on the queues that do not present, most first: "
                      "%lu.%lu dispatches a frame, %lu.%02lu ms a frame in %lu timed frames. A "
                      "dispatch counts from its start to its end, and the presenting queue may "
                      "work in between. Not timed: %lu, and %lu on the big-scratch queue",
                      TENTHS(g_oq.dispatches * 10 / nf), HUNDREDTHS(gpu_ms100(g_oq.ticks, nf)),
                      UL(g_oq.frames), UL(g_oq.untimed), UL(g_oq.big));
    }
    for (;;) {
        uint32_t best = 0;
        for (uint32_t i = 1; i < OQ_KEYS; i++) {
            if (g_oq.e[i].n && (!g_oq.e[best].n || g_oq.e[i].ticks > g_oq.e[best].ticks)) {
                best = i;
            }
        }
        if (!g_oq.e[best].n) {
            break;
        }
        O2N_INFO("frame pacing:   compute %016lx, queue %u: %lu.%02lu ms a frame in %lu.%lu "
                 "dispatches, of which the longest took %lu.%02lu ms",
                 UL(g_oq.e[best].what.key), (unsigned)g_oq.e[best].what.qn,
                 HUNDREDTHS(gpu_ms100(g_oq.e[best].ticks, nf)),
                 TENTHS(g_oq.e[best].n * 10 / nf), HUNDREDTHS(gpu_ms100(g_oq.e[best].max, 1)));
        memset(&g_oq.e[best], 0, sizeof(g_oq.e[best]));
    }
    if (g_oq.other) {
        O2N_INFO("frame pacing:   all further compute shaders took %lu.%02lu ms a frame",
                 HUNDREDTHS(gpu_ms100(g_oq.other, nf)));
    }
    g_oq.frames = g_oq.ticks = g_oq.other = 0;
    g_oq.dispatches = g_oq.untimed = g_oq.big = 0;
}

/* In a stall: how far the GPU is on the queue that presents. A frame's
   timestamps are 0 until the GPU writes them, so the oldest one still 0 is at
   the end of the work it has not finished, and that mark's set or shader says
   what this is (or the work was recorded and never sent). The service thread
   may write the ring meanwhile: take it as a hint. */
static void fp_stall_where(void)
{
    if (!g_fp.marks.cpu) {
        O2N_INFO("stall: GPU position: it cannot be told, as this run takes no timestamps");
        return;
    }
    const uint64_t now = g_fp.frame;
    uint64_t done_frame = 0;
    uint32_t done_marks = 0;
    for (uint64_t r = now >= FP_RING ? now - FP_RING + 1 : 0; r <= now; r++) {
        const uint32_t slot = (uint32_t)(r % FP_RING);
        const FpFrame *f = &g_fp.f[slot];
        if (f->no != r) {
            continue;
        }
        const uint32_t n = f->marks < g_fp.cap ? f->marks : g_fp.cap;
        uint32_t k = 0;
        while (k < n && g_fp.marks.cpu[slot * g_fp.cap + k].ts) {
            k++;
        }
        if (k == n) {
            done_frame = n ? r : done_frame;
            done_marks = n ? n : done_marks;
            continue;
        }
        const char *what = g_fp.kind[slot][k] == O2N_PT_SUBMIT_START ? "the start of a submit"
                           : g_fp.kind[slot][k] == O2N_PT_BIND       ? "a render-target bind"
                                                                     : "the end of a submit";
        const uint32_t set = g_fp.shape[slot][k];
        if (set >= O2N_PT_SHAPES) {
            O2N_INFO("stall: GPU position: in frame %lu the GPU has still to write timestamp %u of "
                     "%u (%s); which set that is in is not known, as the frame had no timestamps "
                     "by pass",
                     UL(r), k + 1, f->marks, what);
            return;
        }
        const O2nPassEnt *const e = &g_fp.pt.e[set];
        char name[96];
        fp_pass_name(set, name, sizeof(name));
        O2N_INFO("stall: GPU position: in frame %lu the GPU did not write timestamp %u of %u (%s). "
                 "The work before it is %s, drawn most with the pixel shaders %016lx %016lx "
                 "%016lx %016lx and the vertex shaders %016lx %016lx",
                 UL(r), k + 1, f->marks, what, name, UL(e->ps_key[0]), UL(e->ps_key[1]),
                 UL(e->ps_key[2]), UL(e->ps_key[3]), UL(e->vs_key[0]), UL(e->vs_key[1]));
        return;
    }
    O2N_INFO("stall: GPU position: the presenting queue is not where it hangs, as the GPU wrote "
             "all timestamps of the last %u frames, up to frame %lu with its %u",
             FP_RING, UL(done_frame), done_marks);
}
_Static_assert(FP_NO_SET >= O2N_PT_SHAPES, "FP_NO_SET is no entry of the pass table");

/* Did the GPU write entry k's grid copy of a diagnostic readback? The block
   is full of 0xEE before. */
static bool rb_landed(const volatile uint8_t *block, uint32_t k)
{
    const volatile uint8_t *s = block + (size_t)k * RB_SAMPLES * RB_STRIDE;
    for (uint32_t i = 0; i < RB_SAMPLES * RB_STRIDE; i++) {
        if (s[i] != 0xEE) {
            return true;
        }
    }
    return false;
}

static void rb_stall_entry(const char *what, uint32_t k)
{
    const RbEnt *e = &g_rb_ent[k];
    O2N_INFO("stall:   %s: entry %u of %u, pass %u %s tex %u (%ux%u fmt 0x%x, level %u "
             "layer %u)",
             what, k + 1, g_rb_n, e->pass, rb_kind(e->kind), e->tex, e->w, e->h, e->fmt, e->level,
             e->layer);
}

/* For queue qi of a readback of n entries: did its copies arrive, and if not,
   between which two did the GPU stop? */
static void rb_stall_queue(uint32_t qi, uint32_t n)
{
    const volatile uint8_t *const block = dkMemBlockGetCpuAddr(g_rb);
    const bool passed = fence_passed(&g_rb_fence[qi]);
    int32_t before = -1;
    uint32_t k = 0;
    for (; k < n; k++) {
        if (g_rb_ent[k].q != qi + 1) {
            continue;
        }
        if (!rb_landed(block, k)) {
            break;
        }
        before = (int32_t)k;
    }
    const bool stopped = k < n;
    O2N_INFO("stall: diagnostic readback, queue %u: %s, and its fence has %s", qi + 1,
             stopped ? "a grid copy did not land" : "every grid copy landed",
             passed ? "passed" : "NOT passed");
    if (stopped && before >= 0) {
        rb_stall_entry("last copied", (uint32_t)before);
    }
    if (stopped) {
        rb_stall_entry("first not copied", k);
    }
}

/* In a stall: the readback of a diagnostic frame puts a barrier and copies
   behind every pass of the game's queues, and a screen dump copies too, so a
   GPU stuck in such a frame may be stuck in the runtime's work. This says if
   they are still waited for, and for each queue the last target whose copy
   arrived and the first whose did not: the GPU stopped between them. */
static void rb_stall_where(void)
{
    static const char *const k_state[] = {"idle", "recording", "waiting for the GPU"};
    const uint32_t state = g_rb_state;
    O2N_INFO("stall: the diagnostic readback is %s (frame %lu, %u target(s)); the screen dump is "
             "%s",
             state < 3 ? k_state[state] : "in no known state", UL(g_rb_frame), g_rb_n,
             g_shot.armed ? "waiting for the GPU" : "not waiting");
    for (uint32_t qi = 0; state && g_rb && qi < PASS_QUEUES; qi++) {
        if (g_rb_fenced[qi]) {
            rb_stall_queue(qi, g_rb_n < RB_MAX ? g_rb_n : RB_MAX);
        }
    }
}

/* The profile probes with hits: "NAME 3, NAME 1", each with the number of
   frames that hit it where frames is given. */
static void fp_probe_list(const uint64_t *hits, const uint32_t *frames, char *out, size_t size)
{
    Text t = text_in(out, size);
    for (uint32_t i = 0; i < O2N_PROBE_SLOTS; i++) {
        if (hits[i]) {
            char name[64];
            o2n_probe_name(i, name, sizeof(name));
            text_add(&t, "%s%s %lu", t.len ? ", " : "", name, UL(hits[i]));
            if (frames) {
                text_add(&t, " (in %u frames)", frames[i]);
            }
        }
    }
}

static const char *mode_name(uint32_t mode, uint32_t off, uint32_t alternate)
{
    return mode == off ? "off" : mode == alternate ? "alternate" : "on";
}

/* Barriers the game's work got, over n frames. */
static void fp_barrier_log(uint64_t n)
{
    const FpWindow *w = &g_fp.w;
    O2N_INFO("frame pacing: the L2 cache was flushed by %lu.%lu barriers a frame, %lu.%lu of which "
             "asked for it. In %lu of these %lu frames barriers that invalidate the texture or "
             "shader cache flushed it too (gpu_barrier_l2 %s)",
             TENTHS(w->l2 * 10 / n), TENTHS(w->l2_asked * 10 / n), UL(w->l2_frames), UL(n),
             mode_name(g_barrier_l2_mode, O2N_BARRIER_L2_OFF, O2N_BARRIER_L2_ALTERNATE));
    const uint64_t added = grown(&g_tb_logged, g_tb_added);
    O2N_INFO("frame pacing: %lu.%lu barriers a frame were added, each where the game bound other "
             "render targets after drawing without a barrier; that was on in %lu of these %lu "
             "frames (gpu_target_barrier %s)",
             TENTHS(added * 10 / n), UL(w->tb_frames), UL(n),
             mode_name(g_target_barrier_mode, O2N_TARGET_BARRIER_OFF,
                       O2N_TARGET_BARRIER_ALTERNATE));
}

/* Pools with command memory. The service thread reads the records in it, and
   a GPU block over it takes the CPU's cache away from them too
   (gpu_cached_pools), which makes that slow. */
static void fp_cmdmem_log(void)
{
    uint32_t pools = 0, blocks = 0;
    const uint32_t top = nvn_pools_top();
    for (uint32_t i = 0; i < top; i++) {
        const NvnPoolHost *p = &g_nvn.pools[i];
        if (p->used && __atomic_load_n(&p->cmdmem, __ATOMIC_RELAXED)) {
            pools++;
            blocks += p->part.list || (p->state == 1 && p->mb);
        }
    }
    O2N_INFO("frame pacing: command memory lies in %u live pool(s), and over %u of these is a GPU "
             "memory block (which the CPU sees %s)",
             pools, blocks, o2n_nvn_pool_cpu_cached(NVN_POOL_CPU_CACHED) ? "cached" : "uncached");
}

/* The game threads add these up in the gate. */
static void fp_lock_spin_log(uint64_t n)
{
    if (g_o2n_lock_spin_mode == O2N_LOCK_SPIN_OFF) {
        return;
    }
    static uint64_t last[5];
    const O2nGateStats *g = &g_o2n_gate_stats;
    const uint64_t locks = grown_at(&last[0], &g->svc_by_num[0x1A]);
    const uint64_t spins = grown_at(&last[1], &g->lock_spins);
    const uint64_t freed = grown_at(&last[2], &g->lock_spin_freed);
    const uint64_t moved = grown_at(&last[3], &g->lock_spin_moved);
    const uint64_t ticks = grown_at(&last[4], &g->lock_spin_ticks);
    const bool on = __atomic_load_n(&g_o2n_lock_spin_on, __ATOMIC_RELAXED);
    /* scripts/pacing.py reads the first part. */
    O2N_INFO_LONG("frame pacing: lock spin: %lu.%lu ms a frame checking on all threads; it was %s "
                  "in these frames (lock_spin %s). The game waited for a lock %lu.%lu times a "
                  "frame (ArbitrateLock), the gate looked at %lu.%lu of those locks itself first, "
                  "%lu.%lu came free without a kernel wait, %lu.%lu got another owner (the game's "
                  "own loop then looks again)",
                  TENTHS(ms10(ticks, n)), on ? "on" : "off",
                  mode_name(g_o2n_lock_spin_mode, O2N_LOCK_SPIN_OFF, O2N_LOCK_SPIN_ALTERNATE),
                  TENTHS(locks * 10 / n), TENTHS(spins * 10 / n), TENTHS(freed * 10 / n),
                  TENTHS(moved * 10 / n));
}

/* The place of the largest of n counts, the first of equal ones. */
static uint32_t largest_at(const uint64_t *count, uint32_t n)
{
    uint32_t at = 0;
    for (uint32_t i = 1; i < n; i++) {
        at = count[i] > count[at] ? i : at;
    }
    return at;
}

/* The calls that most often let the GPU catch up, three at most, by name. */
static void fp_settle_ops(char *buf, size_t size)
{
    uint64_t left[NC_OPS];
    memcpy(left, g_fa_settle_op, sizeof(left));
    Text t = text_in(buf, size);
    for (uint32_t k = 0; k < 3 && text_room(&t, 32); k++) {
        const uint32_t op = largest_at(left, NC_OPS);
        if (!left[op]) {
            break;
        }
        const char *const name = op ? k_nc_names[op] : NULL;
        text_add(&t, "%s%s %lu", k ? ", " : "", name ? name : "other", UL(left[op]));
        left[op] = 0;
    }
    if (!t.len) {
        text_add(&t, "none");
    }
}

/* gpu_frame_ahead. */
static void fp_frame_ahead_log(uint64_t n)
{
    const bool on = __atomic_load_n(&g_nvn_fa.on, __ATOMIC_RELAXED);
    char ops[96];
    fp_settle_ops(ops, sizeof(ops));
    /* scripts/pacing.py reads this one, so it has to fit one log line. */
    O2N_INFO("frame pacing: %lu.%lu waits a frame for its fence ended ahead of the GPU (sync "
             "%u), %lu.%lu service calls a frame let the GPU catch up, for %lu.%lu ms; this "
             "was %s in these frames (gpu_frame_ahead %s)",
             TENTHS(__atomic_load_n(&g_nvn_fa.answers, __ATOMIC_RELAXED) * 10 / n),
             (unsigned)__atomic_load_n(&g_nvn_fa.slot, __ATOMIC_RELAXED),
             TENTHS(g_nvn_fa.settles * 10 / n), TENTHS(ms10(g_nvn_fa.settle_ticks, n)),
             on ? "on" : "off",
             mode_name(g_fa_mode, O2N_FRAME_AHEAD_OFF, O2N_FRAME_AHEAD_ALTERNATE));
    O2N_INFO("frame pacing: frame ahead: not answered early: %lu.%lu waits a frame as the frame "
             "before was not done, %lu.%lu as a later fence was on its queue; the service "
             "calls that waited most: %s",
             TENTHS(__atomic_load_n(&g_nvn_fa.prev_waits, __ATOMIC_RELAXED) * 10 / n),
             TENTHS(__atomic_load_n(&g_nvn_fa.later, __ATOMIC_RELAXED) * 10 / n), ops);
}

/* gpu_sync_ahead. */
static void fp_sync_ahead_log(uint64_t n)
{
    O2N_INFO_LONG("frame pacing: sync ahead (gpu_sync_ahead %s, %s in these frames): %lu.%lu "
                  "waits a frame on the syncs of frames not shown ended before the GPU passed "
                  "their fence; %lu.%lu service calls a frame, %lu.%lu ms, had to wait for "
                  "that GPU work",
                  mode_name(g_sync_ahead_mode, O2N_SYNC_AHEAD_OFF, O2N_SYNC_AHEAD_ALTERNATE),
                  g_sync_ahead ? "on" : "off", TENTHS(g_sa_answers * 10 / n),
                  TENTHS(g_sa_settles * 10 / n), TENTHS(ms10(g_sa_ticks, n)));
}

static void fp_ahead_log(uint64_t n)
{
    if (g_fa_mode != O2N_FRAME_AHEAD_OFF) {
        fp_frame_ahead_log(n);
    }
    if (g_sync_ahead_mode != O2N_SYNC_AHEAD_OFF) {
        fp_sync_ahead_log(n);
    }
}

/* gpu_clear_skip: clears left out, and the five things that most often kept
   the next one from it. */
static void fp_clear_skip_log(uint64_t n)
{
    O2N_INFO("frame pacing: %lu.%lu clears a frame were left out, as they repeat one with the same "
             "targets, values and masks and at least their scissor, with no write in between; that "
             "was on in %lu of these %lu frames (gpu_clear_skip %s)",
             TENTHS(g_cs_skipped * 10 / n), UL(g_fp.w.cs_frames), UL(n),
             mode_name(g_clear_skip_mode, O2N_CLEAR_SKIP_OFF, O2N_CLEAR_SKIP_ALTERNATE));
    char buf[256];
    Text t = text_in(buf, sizeof(buf));
    for (uint32_t k = 0; k < 5 && text_room(&t, 64); k++) {
        uint32_t best = 0;
        for (uint32_t why = 1; why < CS_WHY_COUNT; why++) {
            best = g_cs_disarm[why] > g_cs_disarm[best] ? why : best;
        }
        if (!g_cs_disarm[best]) {
            break;
        }
        const char *name = best >= OP_COUNT ? k_cs_why[best - OP_COUNT] : k_op_name[best];
        text_add(&t, "%s%s %lu.%lu", k ? ", " : " ", name ? name : "?",
                 TENTHS((uint64_t)g_cs_disarm[best] * 10 / n));
        g_cs_disarm[best] = 0;
    }
    O2N_INFO("frame pacing: what ended the frames with an armed clear:%s",
             t.len ? buf : " nothing");
}

/* " KEY 40% KEY 12% ..." of an entry's most used shaders. */
static void fp_shader_list(Text *t, const uint64_t *key, const uint64_t *used, uint64_t draws)
{
    for (uint32_t i = 0; i < O2N_PT_PS && draws; i++) {
        if (used[i] && text_room(t, 32)) {
            text_add(t, " %016lx %lu%%", UL(key[i]), UL(used[i] * 100 / draws));
        }
    }
}

/* The lines of entry i: n frames of counts, read frames of GPU time and
   counters; all is every entry's GPU time. */
static void fp_pass_entry_log(uint32_t i, uint64_t n, uint64_t read, uint64_t all)
{
    const O2nPassEnt *e = &g_fp.pt.e[i];
    char name[72];
    fp_pass_name(i, name, sizeof(name));
    O2N_INFO("frame pacing:   %s: %lu.%02lu ms a frame (%lu%%); each frame had %lu.%lu binds, "
             "%lu.%lu draws, %lu.%lu dispatches, %lu.%lu barriers, %lu.%lu clears and %lu.%lu "
             "copies",
             name, HUNDREDTHS(read && g_fp.tpm ? gpu_ms100(e->ticks, read) : 0),
             UL(all ? e->ticks * 100 / all : 0), TENTHS(e->binds * 10 / n),
             TENTHS(e->draws * 10 / n), TENTHS(e->dispatches * 10 / n),
             TENTHS(e->barriers * 10 / n), TENTHS(e->clears * 10 / n), TENTHS(e->copies * 10 / n));
    if (e->shape.cs) {
        O2N_INFO("frame pacing:     workgroups a frame: %lu.%lu", TENTHS(e->groups * 10 / n));
        return;
    }
    char list[192];
    Text t = text_in(list, sizeof(list));
    fp_shader_list(&t, e->vs_key, e->vs_n, e->draws);
    if (t.len) {
        O2N_INFO("frame pacing:     most draws by vertex shader:%s", list);
    }
    uint64_t c[O2N_PT_CTRS]; /* thousands a frame */
    for (uint32_t k = 0; k < O2N_PT_CTRS; k++) {
        c[k] = read ? e->ctr[k] / read / 1000 : 0;
    }
    O2N_INFO("frame pacing:     shader runs a frame: %luk for vertices, %luk for pixels; the "
             "viewport was between %ux%u and %ux%u",
             UL(c[O2N_PT_CTR_VS]), UL(c[O2N_PT_CTR_FS]), e->vp_min_w, e->vp_min_h, e->vp_max_w,
             e->vp_max_h);
    if (e->vp_min_w != e->vp_max_w) {
        /* A scaled scene: the share of draws at each tenth of the target. */
        uint64_t draws = 0;
        for (uint32_t b = 0; b < O2N_PT_VP_BUCKETS; b++) {
            draws += e->vp_hist[b];
        }
        char hist[160];
        Text h = text_in(hist, sizeof(hist));
        for (uint32_t b = 0; b < O2N_PT_VP_BUCKETS && draws; b++) {
            const uint64_t share = (uint64_t)e->vp_hist[b] * 100u / draws;
            if (!share || !text_room(&h, 24)) {
                continue;
            }
            if (b == O2N_PT_VP_BUCKETS - 1) {
                text_add(&h, " 100%% %lu%%", UL(share));
            } else {
                text_add(&h, " %u-%u%% %lu%%", b * 10u, b * 10u + 9u, UL(share));
            }
        }
        if (h.len) {
            O2N_INFO("frame pacing:     draws by how wide the viewport is in the target:%s", hist);
        }
    }
    if (read && e->draws) {
        /* Runs for each vertex fed in: what is under 1 the GPU's vertex reuse
           saved. */
        const uint64_t in = e->ctr[O2N_PT_CTR_VERTS];
        O2N_INFO("frame pacing:     geometry: each frame %luk vertices went in, with %lu.%02lu "
                 "vertex shader runs apiece; of %luk primitives %luk came to the clipper and %luk "
                 "out of it",
                 UL(c[O2N_PT_CTR_VERTS]), HUNDREDTHS(in ? e->ctr[O2N_PT_CTR_VS] * 100 / in : 0),
                 UL(c[O2N_PT_CTR_PRIMS]), UL(c[O2N_PT_CTR_CLIP_IN]), UL(c[O2N_PT_CTR_CLIP_OUT]));
    }
    t = text_in(list, sizeof(list));
    fp_shader_list(&t, e->ps_key, e->ps_n, e->draws);
    O2N_INFO("frame pacing:     most draws by pixel shader:%s", t.len ? list : " none");
}

/* The replay's part of a summary of n frames, with the sets and shaders that
   took the most GPU time. Counts are taken at replay and times FP_LAG frames
   later: over a window that is as good as the same. */
static void fp_pass_log(uint64_t n)
{
    const FpWindow *w = &g_fp.w;
    O2N_INFO("frame pacing: where the GPU's time went, longest first: compute shaders and sets of "
             "render targets (#k is the frame's k-th bind of that size and format); %lu.%lu binds "
             "a frame, %lu.%lu of them not timed",
             TENTHS(w->binds * 10 / n), TENTHS(w->binds_untimed * 10 / n));
    uint64_t busy[2]; /* without pass timestamps, with */
    for (uint32_t i = 0; i < 2; i++) {
        busy[i] = w->with_frames[i] ? fp_gpu_x10(w->with_busy[i] / w->with_frames[i]) : 0;
    }
    if (g_o2n_gfx.diagnostics) {
        O2N_INFO("frame pacing: GPU busy %lu.%lu ms a frame where passes had timestamps and "
                 "counters (%lu frames) and %lu.%lu where they had none (%lu frames, 1 in %u): the "
                 "difference is what measuring costs",
                 TENTHS(busy[1]), UL(w->with_frames[1]), TENTHS(busy[0]), UL(w->with_frames[0]),
                 FP_CONTROL_EVERY);
    } else {
        O2N_INFO("frame pacing: GPU busy %lu.%lu ms a frame; Diagnostics is off, so passes have no "
                 "timestamps and the sets listed next have no time",
                 TENTHS(busy[0]));
    }
    fp_barrier_log(n);
    if (g_c0_groups_sent) {
        O2N_INFO("frame pacing: workgroup counts in compute bank 0: %lu different ones went in so "
                 "far, %lu of these out of indirect dispatch buffers",
                 UL(g_c0_groups_sent), UL(g_c0_groups_copied));
    }
    fp_cmdmem_log();
    O2N_INFO_LONG("frame pacing: %lu.%lu draws a frame follow compute work that nothing waited for "
                  "(what the game put between: nothing %lu.%lu, just cache invalidations %lu.%lu, "
                  "a barrier for fragments or tiles %lu.%lu); its barriers waited for compute work "
                  "%lu.%lu times a frame; %lu.%lu dispatches a frame follow compute work that "
                  "nothing waited for",
                  TENTHS((g_co_open[0] + g_co_open[1] + g_co_open[2]) * 10 / n),
                  TENTHS(g_co_open[0] * 10 / n), TENTHS(g_co_open[1] * 10 / n),
                  TENTHS(g_co_open[2] * 10 / n), TENTHS(g_co_waited * 10 / n),
                  TENTHS(g_co_cs * 10 / n));
    O2N_INFO("frame pacing: %lu.%lu calls a frame bind something for graphics",
             TENTHS(g_bc_calls * 10 / n));
    O2N_INFO("frame pacing: vertex attributes and streams: %lu.%lu states a frame went out, and "
             "%lu.%lu a frame were the same as before and did not",
             TENTHS(g_vs_sent * 10 / n), TENTHS(g_vs_repeats * 10 / n));
    fp_lock_spin_log(n);
    char hits[640];
    fp_probe_list(w->probe, w->probe_frames, hits, sizeof(hits));
    if (hits[0]) {
        O2N_INFO_LONG("frame pacing: over %lu frames these probes were hit: %s", UL(n), hits);
    }
    if (g_rc_sets || g_render_cond_mode != O2N_RENDER_COND_ON) {
        O2N_INFO("frame pacing: %lu.%lu times a frame a render condition of the game's (for "
                 "occlusion tests); in these frames they %s (gpu_render_condition %s)",
                 TENTHS(g_rc_sets * 10 / n),
                 g_render_cond ? "reached the GPU" : "were left out (everything drawn)",
                 g_render_cond_mode == O2N_RENDER_COND_ON    ? "on"
                 : g_render_cond_mode == O2N_RENDER_COND_OFF ? "off"
                                                             : "alternate");
    }
    fp_ahead_log(n);
    static uint64_t addr_last[3];
    const uint64_t slow = grown_at(&addr_last[0], &g_nvn_addr.slow);
    const uint64_t walks = grown_at(&addr_last[1], &g_nvn_addr.walks);
    const uint64_t ticks = grown_at(&addr_last[2], &g_nvn_addr.ticks);
    O2N_INFO("frame pacing: %lu.%lu buffer addresses a frame share 2 MiB with pool memory; for "
             "%lu.%lu every pool was searched, as the index of GPU blocks (%u entries%s) lacked "
             "them: %lu.%lu ms a frame on the game's threads",
             TENTHS(slow * 10 / n), TENTHS(walks * 10 / n), g_nvn_gpu_spans.n,
             g_nvn_gpu_spans.lost ? " and took no more" : "", TENTHS(ms10(ticks, n)));
    fp_clear_skip_log(n);

    const uint64_t read = w->with_frames[1];
    uint8_t order[FP_PASS_LINES];
    /* First one line for a pass that was drawn at several sizes. */
    o2n_pt_merge_sizes(&g_fp.pt, fp_keep_after());
    const uint32_t lines = o2n_pt_order(&g_fp.pt, order, FP_PASS_LINES);
    uint64_t all = 0, shown = 0;
    for (uint32_t i = 0; i < O2N_PT_SHAPES; i++) {
        all += g_fp.pt.e[i].ticks;
    }
    for (uint32_t i = 0; i < lines; i++) {
        shown += g_fp.pt.e[order[i]].ticks;
        fp_pass_entry_log(order[i], n, read, all);
    }
    if (all > shown) {
        O2N_INFO("frame pacing:   sets not listed took %lu.%02lu ms a frame (%lu%%)",
                 HUNDREDTHS(read && g_fp.tpm ? gpu_ms100(all - shown, read) : 0),
                 UL((all - shown) * 100 / all));
    }
    ds_log(); /* while the table still has the names */
    o2n_pt_reset(&g_fp.pt);
}

/* The CPU, GPU and memory clocks (clkrst, 8.0.0 and later). The system sets
   them, or a tool such as sys-clk; the runtime only chooses the handheld
   performance configuration at boot (boot.c handheld_clocks). Runs at other
   clocks do not compare, so summaries tell them. Opened at boot, as long as
   the runtime has its sm session, and kept: a reading is three requests. */
static ClkrstSession g_clk[3];
static bool g_clk_open;

/* In MHz, 0 for what cannot be read. */
static void fp_clocks(uint32_t mhz[3])
{
    for (uint32_t i = 0; i < 3; i++) {
        u32 hz = 0;
        if (!g_clk_open || R_FAILED(clkrstGetClockRate(&g_clk[i], &hz))) {
            hz = 0;
            mhz[i] = 0;
            continue;
        }
        mhz[i] = (hz + 500000u) / 1000000u;
    }
}

void o2n_nvn_clocks_open(void)
{
    static const PcvModuleId k_modules[3] = {PcvModuleId_CpuBus, PcvModuleId_GPU,
                                             PcvModuleId_EMC};
    Result rc = clkrstInitialize();
    if (R_SUCCEEDED(rc)) {
        uint32_t open = 0;
        while (open < 3 && R_SUCCEEDED(rc = clkrstOpenSession(&g_clk[open], k_modules[open], 3))) {
            open++;
        }
        if (R_FAILED(rc)) {
            while (open > 0) {
                clkrstCloseSession(&g_clk[--open]);
            }
            clkrstExit();
        }
    }
    if (R_FAILED(rc)) {
        O2N_ERR("clocks: the frame pacing summaries leave them out, as clkrst failed (0x%x)", rc);
        return;
    }
    uint32_t mhz[3];
    g_clk_open = true;
    fp_clocks(mhz);
    O2N_INFO("clocks at boot: CPU %u MHz, GPU %u MHz, memory %u MHz (asked for by the system or a "
             "clock tool, not by the runtime)",
             mhz[0], mhz[1], mhz[2]);
}

/* The CPU's part of a summary (o2n/cpuload.h). */
#define FP_CPU_TOP 8
#define FP_CPU_GROUPS 16u

/* The CPU ticks thread h has run; false if the kernel does not say. */
static bool thread_ticks(Handle h, uint64_t *ticks)
{
    u64 t = 0;
    if (R_FAILED(svcGetInfo(&t, InfoType_ThreadTickCount, h, UINT64_MAX))) {
        return false;
    }
    *ticks = t;
    return true;
}

/* Core c's idle ticks, which the kernel tells only on the core itself: this
   thread goes there and stays. */
static Result core_idle(uint32_t c, uint64_t *ticks)
{
    const Result there = svcSetThreadCoreMask(CUR_THREAD_HANDLE, (s32)c, 1u << c);
    return R_FAILED(there) ? there
                           : svcGetInfo(ticks, InfoType_IdleTickCount, INVALID_HANDLE, c);
}

/* Each core's idle ticks. Core 3 is open to this thread only if the title's
   NPDM says so: *has3. */
static Result cores_idle(uint64_t idle[4], bool *has3)
{
    s32 home = 0;
    u64 mask = 0;
    *has3 = false;
    Result rc = svcGetThreadCoreMask(&home, &mask, CUR_THREAD_HANDLE);
    if (R_FAILED(rc)) {
        return rc;
    }
    for (uint32_t c = 0; c < 3 && R_SUCCEEDED(rc); c++) {
        rc = core_idle(c, &idle[c]);
    }
    *has3 = R_SUCCEEDED(rc) && R_SUCCEEDED(core_idle(3, &idle[3]));
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, home, (u32)mask);
    return rc;
}

/* What the game's threads ran since the last report. */
typedef struct {
    uint64_t ticks;
    uint32_t ran; /* threads that ran at all */
    O2nTopItem top[FP_CPU_TOP];
    uint32_t ntop;
    /* Sorted by the console cores the thread is allowed on and the core the
       game wanted for it (-1 stands for more than one). */
    struct {
        uint64_t mask;
        int32_t asked;
        uint32_t threads;
        uint64_t ticks;
    } by[FP_CPU_GROUPS];
    uint32_t nby;
    uint32_t uncounted;
} GameCpu;

/* Adds d ticks of a thread to its group, which are kept in order. */
static void game_cpu_group(GameCpu *g, uint64_t mask, int32_t asked, uint64_t d)
{
    uint32_t at = 0;
    while (at < g->nby &&
           (g->by[at].mask < mask || (g->by[at].mask == mask && g->by[at].asked < asked))) {
        at++;
    }
    if (at == g->nby || g->by[at].mask != mask || g->by[at].asked != asked) {
        if (g->nby == FP_CPU_GROUPS) {
            return;
        }
        memmove(&g->by[at + 1], &g->by[at], (g->nby - at) * sizeof(g->by[0]));
        g->nby++;
        g->by[at].mask = mask;
        g->by[at].asked = asked;
        g->by[at].ticks = 0;
        g->by[at].threads = 0;
    }
    g->by[at].ticks += d;
    g->by[at].threads++;
}

/* A thread that ended since is not in it. */
static void game_cpu_read(GameCpu *g)
{
    static O2nCpuTable seen;
    uint32_t threads[O2N_GATE_MAX_THREADS];
    const uint32_t n = o2n_gate_threads(threads, O2N_GATE_MAX_THREADS);
    g->ticks = 0;
    g->ran = g->ntop = g->nby = 0;
    o2n_cpu_begin(&seen);
    for (uint32_t i = 0; i < n; i++) {
        u64 id = 0;
        uint64_t total;
        if (R_FAILED(svcGetThreadId(&id, threads[i])) || !thread_ticks(threads[i], &total)) {
            continue;
        }
        const uint64_t d = o2n_cpu_delta(&seen, id, total);
        o2n_top_add(g->top, FP_CPU_TOP, &g->ntop, id, d, threads[i]);
        s32 ideal = 0;
        u64 mask = 0;
        if (!d) {
            continue;
        }
        g->ticks += d;
        g->ran++;
        if (R_SUCCEEDED(svcGetThreadCoreMask(&ideal, &mask, threads[i]))) {
            int32_t asked = o2n_gate_vcore_of(id);
            if (asked < 0) {
                asked = __builtin_popcountll(mask) == 1 ? __builtin_ctzll(mask) : -1;
            }
            game_cpu_group(g, mask, asked, d);
        }
    }
    g->uncounted = seen.full;
}

/* The longest call of a kind of the presenting thread since the last report,
   with the code it came from. The gate writes at[] before the length, and
   starts again once that is 0. */
static uint64_t longest_take(uint64_t *length, const uint64_t *from, uint64_t at[O2N_FW_DEPTH])
{
    const uint64_t ticks = __atomic_load_n(length, __ATOMIC_ACQUIRE);
    for (uint32_t i = 0; i < O2N_FW_DEPTH; i++) {
        at[i] = from[i];
    }
    return ticks;
}

/* " A < B < C" for the return addresses in at. */
static void text_callers(Text *t, const uint64_t at[O2N_FW_DEPTH])
{
    for (uint32_t i = 0; i < O2N_FW_DEPTH && at[i]; i++) {
        char where[48];
        o2n_gate_describe(at[i], where, sizeof(where));
        text_add(t, "%s %s", i ? " <" : "", where);
    }
}

/* Ticks by kind of SVC (O2N_FW_*) since last. */
static uint64_t fw_grown(uint64_t *last, const uint64_t *total, uint64_t *by)
{
    uint64_t all = 0;
    for (uint32_t k = 0; k < O2N_FW_KINDS; k++) {
        by[k] = grown_at(&last[k], &total[k]);
        all += by[k];
    }
    return all;
}

/* The game thread that fences frames: its CPU ticks since the last report,
   and the ticks of time that went by. False when they are not known, as at
   the first report about a thread. */
static bool feed_cpu(uint64_t *ran, uint64_t *wall)
{
    static uint64_t last_id, last_ran, last_tick;
    const uint64_t now = armGetSystemTick();
    const uint64_t since = grown(&last_tick, now);
    const uint64_t feed = __atomic_load_n(&g_nvn_feed.fence.tid, __ATOMIC_RELAXED);
    uint32_t threads[O2N_GATE_MAX_THREADS];
    const uint32_t n = feed ? o2n_gate_threads(threads, O2N_GATE_MAX_THREADS) : 0;
    for (uint32_t i = 0; i < n; i++) {
        u64 id = 0;
        uint64_t total;
        if (R_FAILED(svcGetThreadId(&id, threads[i])) || id != feed ||
            !thread_ticks(threads[i], &total)) {
            continue;
        }
        const bool known = last_id == feed && total >= last_ran;
        *ran = total - last_ran;
        *wall = since;
        last_id = feed;
        last_ran = total;
        return known && since;
    }
    return false;
}

/* What bins of counters grew by, and the sum of that. */
static uint64_t bins_grown(uint64_t *last, const uint64_t *total, uint64_t *by, uint32_t n)
{
    uint64_t all = 0;
    for (uint32_t i = 0; i < n; i++) {
        by[i] = grown_at(&last[i], &total[i]);
        all += by[i];
    }
    return all;
}

/* The hand-off from the thread that fences the frames to the one that waits
   for them (NvnFeedStat): the sync waited for longest in the frames before,
   how soon the next fence came after a wait, and what the fencing thread did
   meanwhile. */
static void fp_feed_log(uint64_t n)
{
    static NvnFeedStat last;
    static uint64_t fw_last[O2N_FW_KINDS];
    uint64_t gaps[6], win[6], ctl[8], fw[O2N_FW_KINDS];
    const uint64_t waits = grown_at(&last.wait.n, &g_nvn_feed.wait.n);
    const uint64_t wait_ticks = grown_at(&last.wait.ticks, &g_nvn_feed.wait.ticks);
    const uint64_t fences = grown_at(&last.fence.n, &g_nvn_feed.fence.n);
    const uint64_t gap_ticks = grown_at(&last.fence.gap_ticks, &g_nvn_feed.fence.gap_ticks);
    const uint64_t win_ticks = grown_at(&last.window.ticks, &g_nvn_feed.window.ticks);
    (void)bins_grown(last.fence.gap_bins, g_nvn_feed.fence.gap_bins, gaps, 6);
    const uint64_t win_waits = bins_grown(last.window.bins, g_nvn_feed.window.bins, win, 6);
    const uint64_t ctl_waits = bins_grown(last.pair_bins, g_nvn_feed.pair_bins, ctl, 8);
    const uint64_t in_svcs = fw_grown(fw_last, g_o2n_feed_waits.ticks, fw);
    uint64_t ran, wall;
    const bool ran_known = feed_cpu(&ran, &wall);
    if (waits) {
        const uint64_t waiter = __atomic_load_n(&g_nvn_feed.wait.tid, __ATOMIC_RELAXED);
        const uint64_t feeder = __atomic_load_n(&g_nvn_feed.fence.tid, __ATOMIC_RELAXED);
        O2N_INFO_LONG("frame pacing: frame hand-off: thread %lu waited for the frame fence for "
                      "%lu.%lu ms a frame (%lu waits), and thread %lu%s fenced it again after "
                      "%lu.%lu ms on average. By time: under 1 ms %lu, 1-3 %lu, 3-6 %lu, 6-10 "
                      "%lu, 10-20 %lu, more %lu",
                      UL(waiter), TENTHS(ms10(wait_ticks, n)), UL(waits), UL(feeder),
                      waiter == feeder ? " (the same)" : "",
                      TENTHS(fences ? ms10(gap_ticks, fences) : 0), UL(gaps[0]), UL(gaps[1]),
                      UL(gaps[2]), UL(gaps[3]), UL(gaps[4]), UL(gaps[5]));
#define FW(k) o2n_fw_kind_name(k), TENTHS(ms10(fw[k], n))
        O2N_INFO("frame pacing: SVCs by the thread that fences, ms a frame: %lu.%lu; %s %lu.%lu, "
                 "%s %lu.%lu, %s %lu.%lu, %s %lu.%lu, %s %lu.%lu, %s %lu.%lu, %s %lu.%lu",
                 TENTHS(ms10(in_svcs, n)), FW(O2N_FW_CONDVAR), FW(O2N_FW_LOCK), FW(O2N_FW_SYNC),
                 FW(O2N_FW_ADDRESS), FW(O2N_FW_SLEEP), FW(O2N_FW_IPC), FW(O2N_FW_OTHER));
#undef FW
        if (ran_known) {
            /* At least: the CPU time of its SVCs is in both figures. */
            const uint64_t ready = wall > ran + in_svcs ? wall - ran - in_svcs : 0;
            O2N_INFO("frame pacing: the thread that fences had %lu.%lu ms of CPU a frame (%lu.%lu "
                     "inside supervisor calls), and lacked a core for %lu.%lu or more though it "
                     "could run (pauses and runtime work outside those calls included)",
                     /* read by scripts/runlines.py */
                     TENTHS(ms10(ran, n)), TENTHS(ms10(in_svcs, n)), TENTHS(ms10(ready, n)));
        }
    }
    if (ctl_waits) {
        O2N_INFO_LONG("frame pacing: from the end of a thread's window texture wait to the end of "
                      "its next GPU wait, which a few games set their frame rate by: below 25 ms "
                      "%lu, 25-30 %lu, 30-32 %lu, 32-33 %lu, 33-34 %lu, 34-40 %lu, 40-50 %lu, "
                      "longer %lu",
                      UL(ctl[0]), UL(ctl[1]), UL(ctl[2]), UL(ctl[3]), UL(ctl[4]), UL(ctl[5]),
                      UL(ctl[6]), UL(ctl[7]));
    }
    if (win_waits) {
        /* Some games return from 20 to 30 frames a second only after a wait
           longer than a limit of theirs. */
        O2N_INFO("frame pacing: thread %lu waited %lu.%lu ms a frame for window textures; of %lu "
                 "waits took below 1 ms %lu, 1-3 %lu, 3-6 %lu, 6-10 %lu, 10-20 %lu, from 20 on %lu",
                 UL(__atomic_load_n(&g_nvn_feed.window.tid, __ATOMIC_RELAXED)),
                 TENTHS(ms10(win_ticks, n)), UL(win_waits), UL(win[0]), UL(win[1]), UL(win[2]),
                 UL(win[3]), UL(win[4]), UL(win[5]));
    }
    uint64_t most = 0;
    (void)o2n_nvn_feed_pick(&most); /* the sync for the frames to come */
}

/* The runtime's own threads by name, and the game's yields and sleeps. */
static void fp_own_threads_log(uint64_t n, uint32_t count, const char *const *names,
                               const uint64_t *ran, const O2nGateSleeps *s)
{
    char buf[O2N_LOG_LONG_MAX - 256];
    Text t = text_in(buf, sizeof(buf));
    for (uint32_t i = 0; i < count && text_room(&t, 32); i++) {
        if (ran[i] != UINT64_MAX) {
            text_add(&t, "%s%s %lu.%lu", t.len ? ", " : "", names[i], TENTHS(ms10(ran[i], n)));
        }
    }
    const uint64_t slept = s->sleeps ? s->sleep_ns / s->sleeps / 100ull : 0;
    O2N_INFO_LONG("frame pacing:   threads of the runtime, ms a frame: %s; the game yielded "
                  "%lu.%lu times a frame, which became sleeps of %u us, and slept %lu.%lu times a "
                  "frame by itself, %lu.%lu us on average",
                  count ? buf : "none", TENTHS(s->yields * 10 / n),
                  (unsigned)(O2N_GATE_YIELD_SLEEP_NS / 1000ull), TENTHS(s->sleeps * 10 / n),
                  TENTHS(slept));
}

/* The busiest game threads of a report. */
static void fp_game_threads_log(const GameCpu *g, uint64_t n)
{
    char line[O2N_LOG_LINE_MAX];
    Text t = text_in(line, sizeof(line));
    text_add(&t, "frame pacing: the game's threads that ran most (id, priority, cores, ms a "
                 "frame):");
    for (uint32_t i = 0; i < g->ntop && g->top[i].value; i++) {
        s32 prio = -1, ideal = 0;
        u64 mask = 0;
        svcGetThreadPriority(&prio, (Handle)g->top[i].extra);
        svcGetThreadCoreMask(&ideal, &mask, (Handle)g->top[i].extra);
        text_add(&t, "%s %lu %d 0x%lx %lu.%lu", i ? "," : "", UL(g->top[i].id), prio, UL(mask),
                 TENTHS(ms10(g->top[i].value, n)));
    }
    if (g->uncounted) {
        text_add(&t, "; %u threads not counted (table full)", g->uncounted);
    }
    O2N_INFO("%s", line);
}

/* CPU time in the last n frames: how busy the cores were and with what. The
   first call only takes the starting values. */
static void fp_cpu_log(uint64_t n)
{
    static uint64_t tick_last, idle_last[4], svc_last;
    uint64_t idle[4] = {0}, busy[4], ran = 0;
    bool has3;
    const Result idle_rc = cores_idle(idle, &has3);
    const bool first = !tick_last;
    const uint64_t wall = grown(&tick_last, armGetSystemTick());
    static GameCpu game;
    game_cpu_read(&game);
    for (uint32_t i = 0; i < FP_FRAME_TOP; i++) {
        const bool on = i < FP_CPU_TOP && i < game.ntop && game.top[i].value;
        g_fp_top[i].h = on ? (Handle)game.top[i].extra : 0;
        g_fp_top[i].id = on ? game.top[i].id : 0;
    }
    (void)thread_ticks(CUR_THREAD_HANDLE, &ran);
    const uint64_t service = grown(&svc_last, ran);

    /* The presenting thread's SVCs, which the gate adds up. */
    static uint64_t fw_ticks_last[O2N_FW_KINDS], fw_calls_last[O2N_FW_KINDS];
    O2nFrameWaits *fw = &g_o2n_frame_waits;
    uint64_t fw_ticks[O2N_FW_KINDS], fw_calls[O2N_FW_KINDS];
    const uint64_t fw_all = fw_grown(fw_ticks_last, fw->ticks, fw_ticks);
    const uint64_t fw_all_calls = fw_grown(fw_calls_last, fw->calls, fw_calls);
    uint64_t call_at[O2N_FW_DEPTH], sleep_at[O2N_FW_DEPTH];
    const uint64_t longest = longest_take(&fw->longest, fw->longest_at, call_at);
    const uint32_t longest_svc = fw->longest_svc;
    __atomic_store_n(&fw->longest, 0, __ATOMIC_RELEASE);
    const uint64_t longest_sleep = longest_take(&fw->sleep_longest, fw->sleep_at, sleep_at);
    const int64_t sleep_asked = fw->sleep_asked;
    __atomic_store_n(&fw->sleep_longest, 0, __ATOMIC_RELEASE);

    /* Core 3 counts with the others only if threads of the game's process are
       on it (fourth_core). */
    const bool use3 = has3 && g_o2n_gate.service3;
    uint64_t busy_all = 0;
    for (int c = 0; c < 4; c++) {
        const uint64_t idled = grown(&idle_last[c], idle[c]);
        busy[c] = wall > idled ? wall - idled : 0;
        if (c < 3 || use3) {
            busy_all += busy[c];
        }
    }

    static uint64_t own_last[O2N_GATE_OWN_MAX];
    const char *own_names[O2N_GATE_OWN_MAX];
    uint32_t own_threads[O2N_GATE_OWN_MAX];
    uint64_t own[O2N_GATE_OWN_MAX]; /* UINT64_MAX: not readable */
    const uint32_t nown = o2n_gate_own_threads(own_names, own_threads, O2N_GATE_OWN_MAX);
    for (uint32_t i = 0; i < nown; i++) {
        uint64_t total;
        own[i] = UINT64_MAX;
        if (thread_ticks(own_threads[i], &total)) {
            own[i] = total >= own_last[i] ? total - own_last[i] : 0;
            own_last[i] = total;
        }
    }
    static O2nGateSleeps sleeps_last;
    O2nGateSleeps sleeps;
    sleeps.yields = grown_at(&sleeps_last.yields, &g_o2n_gate_sleeps.yields);
    sleeps.sleeps = grown_at(&sleeps_last.sleeps, &g_o2n_gate_sleeps.sleeps);
    sleeps.sleep_ns = grown_at(&sleeps_last.sleep_ns, &g_o2n_gate_sleeps.sleep_ns);
    if (first || !n) {
        return;
    }

    if (R_FAILED(idle_rc)) {
        O2N_INFO("frame pacing: %lu.%lu ms of a frame on the CPU: %lu.%lu by the game (%u "
                 "threads), %lu.%lu by the service thread; the cores' idle times could not be read "
                 "(0x%x)",
                 TENTHS(ms10(wall, n)), TENTHS(ms10(game.ticks, n)), game.ran,
                 TENTHS(ms10(service, n)), idle_rc);
    } else {
        const uint64_t known = game.ticks + service;
        O2N_INFO("frame pacing: CPU a frame, of %lu.%lu ms: core 0 busy %lu.%lu, core 1 %lu.%lu, "
                 "core 2 %lu.%lu; that is %lu.%lu ms of game threads (%u ran), %lu.%lu of the "
                 "service thread and %lu.%lu of others (runtime, ended threads, other processes)",
                 TENTHS(ms10(wall, n)), TENTHS(ms10(busy[0], n)), TENTHS(ms10(busy[1], n)),
                 TENTHS(ms10(busy[2], n)), TENTHS(ms10(game.ticks, n)), game.ran,
                 TENTHS(ms10(service, n)), TENTHS(ms10(busy_all > known ? busy_all - known : 0, n)));
        if (has3) {
            const char *const whose =
                g_o2n_gate.core3 ? "and, in the figures above too, the graphics service thread "
                                   "and what the game pins to its core 3 (fourth_core on)"
                : use3 ? "and, in the figures above too, the graphics service thread (fourth_core "
                         "service)"
                       : "and nothing of the game's process (fourth_core off)";
            O2N_INFO("frame pacing:   work on core 3: %lu.%lu ms, by system services %s",
                     TENTHS(ms10(busy[3], n)), whose);
        }
    }
    {
        char buf[O2N_LOG_LONG_MAX - 256];
        Text t = text_in(buf, sizeof(buf));
        for (uint32_t i = 0; i < game.nby && text_room(&t, 48); i++) {
            text_add(&t, "%s0x%lx ", i ? ", " : "", UL(game.by[i].mask));
            if (game.by[i].asked >= 0) {
                text_add(&t, "game core %d", (int)game.by[i].asked);
            } else {
                text_add(&t, "several");
            }
            text_add(&t, " %lu.%lu (%u)", TENTHS(ms10(game.by[i].ticks, n)), game.by[i].threads);
        }
        O2N_INFO_LONG("frame pacing:   the game's threads, by the console's cores and by the core "
                      "the game wanted, ms a frame (how many): %s",
                 game.nby ? buf : "none");
    }
    fp_own_threads_log(n, nown, own_names, own, &sleeps);
    fp_game_threads_log(&game, n);
#define FW(k) o2n_fw_kind_name(k), TENTHS(ms10(fw_ticks[k], n)), TENTHS(fw_calls[k] * 10 / n)
    O2N_INFO("frame pacing: SVCs by the thread that presents, ms a frame (how many): %lu.%lu "
             "(%lu.%lu); %s %lu.%lu (%lu.%lu), %s %lu.%lu (%lu.%lu), %s %lu.%lu (%lu.%lu)",
             TENTHS(ms10(fw_all, n)), TENTHS(fw_all_calls * 10 / n), FW(O2N_FW_CONDVAR),
             FW(O2N_FW_LOCK), FW(O2N_FW_SYNC));
    O2N_INFO("frame pacing: ... %s %lu.%lu (%lu.%lu), %s %lu.%lu (%lu.%lu), %s %lu.%lu (%lu.%lu), "
             "%s %lu.%lu (%lu.%lu); at most %lu.%lu ms in one (%s), by:",
             FW(O2N_FW_ADDRESS), FW(O2N_FW_SLEEP), FW(O2N_FW_IPC), FW(O2N_FW_OTHER),
             TENTHS(ms10(longest, 1)), o2n_gate_svc_name(longest_svc));
#undef FW
    char line[O2N_LOG_LINE_MAX];
    Text t = text_in(line, sizeof(line));
    text_add(&t, "frame pacing:  ");
    text_callers(&t, call_at);
    O2N_INFO("%s", line);
    if (longest_sleep) {
        /* What it asked for tells a sleep to a deadline (less when the frame
           took longer) from a fixed one (the frame's other waits come on top).
           0, -1 and -2 are yields. */
        t = text_in(line, sizeof(line));
        text_add(&t, "frame pacing: no sleep took longer than %lu.%lu ms (%ld us were wanted), "
                     "made by:",
                 TENTHS(ms10(longest_sleep, 1)),
                 (long)(sleep_asked > 0 ? sleep_asked / 1000 : sleep_asked));
        text_callers(&t, sleep_at);
        O2N_INFO("%s", line);
    }
    fp_feed_log(n);
}

/* Frame times of the whole run (the game's last-summary.txt). */
static O2nFrameHist g_ft_all;

size_t o2n_nvn_lows_text(char *out, size_t outsz)
{
    const int len = g_ft_all.n ? o2n_ft_text(&g_ft_all, out, outsz) : 0;
    return len > 0 && (size_t)len < outsz ? (size_t)len : 0;
}

/* The game's occlusion counts (g_sc), and the last of them one by one, by
   the present after which they were asked for. */
static void fp_samples_log(void)
{
    if (!g_sc.n && !g_sc.nocpu && !g_sc.lost) {
        return;
    }
    O2N_INFO_LONG("frame pacing: sample counts (the game's occlusion queries): the game read %lu, "
                  "each after the GPU was past it: from %lu to %lu, with %lu times 0. It was at "
                  "most %u present(s) after the frame that asked. %lu had their old timestamp "
                  "still (the GPU's write did not show there), %lu were not in CPU memory, and %lu "
                  "did not come in time",
                  UL(g_sc.n), UL(g_sc.min), UL(g_sc.max), UL(g_sc.zero), g_sc.lag_max,
                  UL(g_sc.same_ts), UL(g_sc.nocpu), UL(g_sc.lost));
    char buf[512];
    Text t = text_in(buf, sizeof(buf));
    const uint32_t count = g_sc.nlast < SC_LAST ? g_sc.nlast : SC_LAST;
    uint32_t before = 0;
    for (uint32_t i = 0; i < count && text_room(&t, 56); i++) {
        const uint32_t at = (g_sc.nlast - count + i) % SC_LAST, gen = g_sc.last_gen[at];
        if (i == 0 || gen != before) {
            text_add(&t, "%safter present %u:", i ? "; " : "", gen);
        }
        before = gen;
        text_add(&t, " %lu", UL(g_sc.last[at]));
    }
    O2N_INFO_LONG("frame pacing: the %u newest sample counts, oldest request first: %s", count,
                  buf);
    g_sc.n = g_sc.zero = g_sc.same_ts = g_sc.nocpu = g_sc.lost = 0;
    g_sc.min = g_sc.max = 0;
    g_sc.lag_max = 0;
}

/* The present gate, or fps_limit alone. */
static void fp_gate_log(void)
{
    if (!nvn_pgate_on()) {
        if (g_o2n_gfx.fps_limit) {
            O2N_INFO("frame pacing: fps_limit %u holds the game thread up before a present until "
                     "1/%u s has passed since the last; the times above contain that",
                     g_o2n_gfx.fps_limit, g_o2n_gfx.fps_limit);
        }
        return;
    }
    static uint64_t unshown_last, dropped_last, recs_last, full_last, held_last, sent_last;
    const NvnGateCounts gate = nvn_pgate_counts();
    O2N_INFO_LONG("frame pacing: present gate: it now shows 1 frame in %u (for fps_limit %u: from "
                  "1 in %u to 1 in %u; raised %lu times so far, lowered %lu, %lu hitches not "
                  "counted). Shown frames that ended a group of 1: %lu, of 2: %lu, of 3: %lu, of "
                  "4: %lu. Frames not shown made %lu submits, and %lu of their records were left "
                  "out",
                  __atomic_load_n(&g_nvn_gate.k, __ATOMIC_RELAXED), g_o2n_gfx.fps_limit,
                  o2n_pgate_k_min(g_o2n_gfx.fps_limit, g_nvn_gate.k_max), g_nvn_gate.k_max,
                  UL(g_pg_ctl.ups), UL(g_pg_ctl.downs), UL(g_pg_ctl.hitches), UL(g_pg_groups[1]),
                  UL(g_pg_groups[2]), UL(g_pg_groups[3]), UL(g_pg_groups[4]),
                  UL(grown(&unshown_last, g_pg_unshown)),
                  UL(grown(&dropped_last, g_pg_dropped)));
    memset(g_pg_groups, 0, sizeof(g_pg_groups));
    /* In two lines: a log line holds O2N_LOG_LINE_MAX. */
#define PART(p) UL(g_un_ran[p]), UL(g_un_dropped[p])
    O2N_INFO_LONG("frame pacing: present gate: work of frames not shown, run / left out: passes "
                  "%lu / %lu, dispatches %lu / %lu, clears of textures %lu / %lu and of buffers "
                  "%lu / %lu, resolves %lu / %lu",
                  PART(UN_PASS), PART(UN_CS), PART(UN_CLEAR), PART(UN_BUF), PART(UN_RESOLVE));
#undef PART
    const char *const rule =
        g_nvn_gate.nkeep ? "the shaders of present_gate_keep, and new work (it is among the passes "
                           "and texture clears above)"
                         : "all that not each of the last 30 shown frames did";
    O2N_INFO("frame pacing: present gate: what runs is %s (%lu kept draws). So far %lu frames had "
             "to wait for one the game shows itself, and %lu were shown for the gate alone",
             rule, UL(g_un_ran[UN_DRAW]), UL(gate.waited), UL(gate.forced));
    const uint64_t recs = grown(&recs_last, g_rp[1].recs), full = grown(&full_last, g_un_full);
    const uint64_t quick = recs > full ? recs - full : 0;
    O2N_INFO("frame pacing: present gate: of the %lu records of frames not shown %lu only passed "
             "by (state, bindings and draws left out); %lu state records were held back, and %lu "
             "of the values in them sent later",
             UL(recs), UL(quick), UL(grown(&held_last, g_held_recs)),
             UL(grown(&sent_last, g_held_sent)));
    if (g_un_new_full) {
        O2N_INFO("frame pacing: present gate: a group of frames not shown had more than %u new "
                 "keys %lu times so far, and those past that were new only once",
                 UNSHOWN_NEW_KEYS, UL(g_un_new_full));
    }
    if (g_un_evicted) {
        O2N_INFO("frame pacing: present gate: the table of what shown frames did was full, and "
                 "lost %lu keys since the start", UL(g_un_evicted));
    }
    memset(g_un_ran, 0, sizeof(g_un_ran));
    memset(g_un_dropped, 0, sizeof(g_un_dropped));
}

/* Presents by swap interval, and the game's own frame steps. */
static void fp_steps_log(void)
{
    static uint64_t interval_last[5], changes_last;
    uint64_t by_interval[5];
    for (uint32_t i = 0; i < 5; i++) {
        by_interval[i] = grown(&interval_last[i], g_sc_int_n[i]);
    }
    O2N_INFO("frame pacing: presents shown for 1 refresh: %lu, for 2: %lu, for 3: %lu, for 4 or "
             "more: %lu; the interval changed %lu times",
             UL(by_interval[1]), UL(by_interval[2]), UL(by_interval[3]), UL(by_interval[4]),
             UL(grown(&changes_last, g_sc_int_changes)));
    if (!nvn_steps_on()) {
        return;
    }
    static uint64_t steps_last[O2N_PGATE_KMAX + 1], gaps_last;
    const NvnStepCounts now = nvn_steps_counts();
    uint64_t steps[O2N_PGATE_KMAX + 1];
    for (uint32_t i = 0; i <= O2N_PGATE_KMAX; i++) {
        steps[i] = grown(&steps_last[i], now.by_k[i]);
    }
    O2N_INFO("frame pacing: frame steps: %lu frames of one step of the game, %lu of two, %lu of "
             "three, %lu of four (fps_limit %u: from %u to %u steps, a frame held for %u "
             "refresh(es)); after a gap %lu began anew",
             UL(steps[1]), UL(steps[2]), UL(steps[3]), UL(steps[4]), g_o2n_gfx.fps_limit,
             now.k_min, now.k_max, now.k_min, UL(grown(&gaps_last, now.gaps)));
    enum { PLACES = 8 }; /* that the line has room for */
    NvnOneStep one;
    nvn_steps_one_take(&one);
    char buf[PLACES * 24 + 1];
    Text t = text_in(buf, sizeof(buf));
    uint32_t places = 0;
    for (uint32_t i = 0; i < NVN_STEP_PLACES && places < PLACES; i++) {
        if (one.count[i]) {
            text_add(&t, "%s0x%x %u", places++ ? ", " : "", one.place[i], one.count[i]);
        }
    }
    if (!places && !one.none && !one.other && !one.hidden) {
        return;
    }
    O2N_INFO_LONG("frame pacing: frame steps: where the frames of one step come from, as an offset "
                  "the profile's code gives: %s%sno place %u, places past these %u; the present "
                  "gate had begun %u of the frames as not shown",
                  buf, places ? "; " : "", one.none, one.other, one.hidden);
}

/* The scene's GPU time (sgt_note) and the runtime's own scene size. */
static void fp_scene_log(void)
{
    if (g_nvn_gpu_time.fps) {
        const uint32_t fps = sgt_fps_now();
        const uint64_t reads = __atomic_load_n(&g_nvn_gpu_time.reads, __ATOMIC_RELAXED);
        const uint64_t frames = g_sgt.n ? g_sgt.n : 1;
        O2N_INFO_LONG("frame pacing: scene GPU time for the %s resolution controller: %lu shown "
                      "frames were timed, with %lu.%lu ms on the GPU on average and %lu.%lu ms at "
                      "most, where %u fps leave %lu.%lu ms. %lu.%lu ms on average came on top for "
                      "the time the GPU does not run (from the %lu frames that were late). Not "
                      "timed: %lu hitches, and %lu frames with too many timestamps. The controller "
                      "read the figure %lu times. Holds so far: %lu for frames over the budget, "
                      "%lu under it",
                      g_nvn_live.on ? "runtime's" : "game's", UL(g_sgt.n),
                      TENTHS(g_sgt.sum_us / frames / 100), TENTHS(g_sgt.max_us / 100), fps,
                      TENTHS(1000000u / fps / 100), TENTHS(g_sgt.rest_us / frames / 100),
                      UL(g_sgt.late), UL(g_sgt.hitches), UL(g_sgt.full),
                      UL(grown(&g_sgt.reads0, reads)),
                      UL(__atomic_load_n(&g_nvn_gpu_time.holds[0], __ATOMIC_RELAXED)),
                      UL(__atomic_load_n(&g_nvn_gpu_time.holds[1], __ATOMIC_RELAXED)));
        g_sgt.n = g_sgt.sum_us = g_sgt.max_us = g_sgt.rest_us = 0;
        g_sgt.late = g_sgt.hitches = g_sgt.full = 0;
    }
    if (g_nvn_live.on) {
        const uint64_t size = __atomic_load_n(&g_nvn_live.size, __ATOMIC_ACQUIRE);
        O2N_INFO("frame pacing: the live scene size is %ux%u, after %lu steps down and %lu up",
                 (unsigned)(uint32_t)size, (unsigned)(size >> 32),
                 UL(__atomic_load_n(&g_nvn_live.moves[0], __ATOMIC_RELAXED)),
                 UL(__atomic_load_n(&g_nvn_live.moves[1], __ATOMIC_RELAXED)));
    }
}

/* The replay of the game's submits, the lists it sent early, and the gaps
   the GPU had between them. */
static void fp_replay_log(uint64_t n)
{
    static uint64_t lists_last, lists_un_last, dry_last, skipped_last, waited_last;
    const uint64_t lists = grown(&lists_last, g_split_lists);
    const uint64_t lists_un = grown(&lists_un_last, g_split_lists_un);
    const uint64_t dry = grown(&dry_last, g_split_dry);
    O2N_INFO_LONG("frame pacing: early lists (the replay of a submit gives the GPU what it has "
                  "after 0.5 ms and then each 1.5 ms, or after 0.3 ms if the GPU has run dry): "
                  "%lu.%lu a frame, of which %lu.%lu in frames not shown and %lu.%lu sent early "
                  "for a dry GPU",
                  TENTHS(lists * 10 / n), TENTHS(lists_un * 10 / n), TENTHS(dry * 10 / n));
    static uint64_t rp_last[2][3];
    uint64_t submits[2], ticks[2], recs[2];
    for (uint32_t k = 0; k < 2; k++) {
        submits[k] = grown(&rp_last[k][0], g_rp[k].n);
        ticks[k] = grown(&rp_last[k][1], g_rp[k].ticks);
        recs[k] = grown(&rp_last[k][2], g_rp[k].recs);
    }
    const uint64_t skipped = grown(&skipped_last, g_prog_skipped);
    const uint64_t waited = grown(&waited_last, g_prog_waited);
    /* At 19.2 MHz 1920 ticks are a tenth of a millisecond, and 12 are 625 ns. */
#define SIDE(k)                                                                                    \
    TENTHS(submits[k] * 10 / n), TENTHS(ticks[k] / 1920 / n), UL(recs[k] / n),                     \
        UL(recs[k] ? ticks[k] * 625 / 12 / recs[k] : 0)
    O2N_INFO_LONG("frame pacing: replay of the game's submits, in a frame: %lu.%lu submits took "
                  "%lu.%lu ms with %lu records (each %lu ns) for frames shown, %lu.%lu submits "
                  "%lu.%lu ms with %lu records (each %lu ns) for frames not shown. Of the waits "
                  "for fences %lu.%lu were known to be over by the lists' progress reports, and "
                  "%lu.%lu were made",
                  SIDE(0), SIDE(1), TENTHS(skipped * 10 / n), TENTHS(waited * 10 / n));
#undef SIDE
    const FpWindow *w = &g_fp.w;
    const uint64_t gaps = w->gap_n ? w->gap_n : 1, edges = w->edge_n ? w->edge_n : 1;
    /* scripts/pacing.py reads the first figure. */
    O2N_INFO_LONG("frame pacing: GPU gaps, ms a frame without timed work on the queue that "
                  "presents: %lu.%lu from a frame's end to the next one's first submit, %lu.%lu "
                  "between submits, %lu.%lu between a submit's early lists, as the replay was "
                  "behind the GPU (%lu.%lu of that in frames not shown). Work of other queues, the "
                  "present's copy and waits for fences are in them too (%lu and %lu frames read)",
                  TENTHS(fp_gpu_x10(w->gap_edge / edges)),
                  TENTHS(fp_gpu_x10(w->gap_submit / gaps)),
                  TENTHS(fp_gpu_x10(w->gap_split / gaps)),
                  TENTHS(fp_gpu_x10(w->gap_split_un / gaps)), UL(w->edge_n), UL(w->gap_n));
}

/* How busy the GPU and the service thread were, and the GPU's clock. */
static void fp_busy_log(uint64_t n)
{
    const FpWindow *w = &g_fp.w;
    const uint64_t *op_ns = &w->tot[TOT_NC];
    uint32_t top[3];
    uint64_t service = 0, in_top[3];
    fp_top_ops(op_ns, top, 3);
    for (uint32_t op = 0; op < NC_OPS; op++) {
        service += op_ns[op];
    }
    for (uint32_t i = 0; i < 3; i++) {
        in_top[i] = top[i] < NC_OPS ? ns_ms10(op_ns[top[i]], n) : 0;
    }
    const uint64_t read = n - w->late;
    O2N_INFO_LONG("frame pacing: GPU busy %lu.%lu %s a frame (at %lu GPU ticks per ms; not read: "
                  "%lu frames, not timed: %lu submits); the service thread worked %lu.%lu ms a "
                  "frame, the most of it on %s %lu.%lu, %s %lu.%lu and %s %lu.%lu",
                  TENTHS(read ? fp_gpu_x10(w->busy / read) : 0), g_fp.tpm ? "ms" : "kticks",
                  UL(g_fp.tpm), UL(w->late), UL(w->untimed), TENTHS(ns_ms10(service, n)),
                  fp_op_name(top[0]), TENTHS(in_top[0]), fp_op_name(top[1]), TENTHS(in_top[1]),
                  fp_op_name(top[2]), TENTHS(in_top[2]));
    if (w->clk_n) {
        const int64_t lo = w->clk_min / 100000, hi = w->clk_max / 100000;
        /* Up to the ms read by scripts/pacing.py. */
        O2N_INFO("frame pacing: GPU clock: on the CPU's clock the GPU ended a frame %s%ld.%ld to "
                 "%s%ld.%ld ms after its present (%lu frames; near 0 when the two clocks began "
                 "together)",
                 lo < 0 ? "-" : "", labs((long)lo) / 10, labs((long)lo) % 10, hi < 0 ? "-" : "",
                 labs((long)hi) / 10, labs((long)hi) % 10, UL(w->clk_n));
    }
}

/* What the threads waited for. */
static void fp_waits_log(uint64_t n)
{
    const uint64_t *t = g_fp.w.tot;
    if (g_serialize) {
        O2N_INFO("frame pacing: gpu_serialize, in a frame: %lu.%lu waits of %lu.%lu ms together "
                 "for queues with work since the wait before, %lu.%lu of %lu.%lu ms for queues "
                 "without",
                 TENTHS(t[TOT_SER_SENT_N] * 10 / n), TENTHS(ms10(t[TOT_SER_SENT], n)),
                 TENTHS(t[TOT_SER_IDLE_N] * 10 / n), TENTHS(ms10(t[TOT_SER_IDLE], n)));
    }
    const uint64_t present_ns = t[TOT_NC + NC_PRESENT];
    /* Two lines, each whole for scripts/pacing.py. */
    O2N_INFO("frame pacing: lazy memory: %lu blocks mapped for the GPU, %lu faults, %lu pauses to "
             "reclaim, %lu chunks unpacked (%lu.%lu ms a frame), %lu pauses because memory had run "
             "out",
             UL(t[TOT_BLOCKS]), UL(t[TOT_FAULTS]), UL(t[TOT_PAUSES]), UL(t[TOT_ZBACK]),
             TENTHS(ns_ms10(t[TOT_ZBACK_NS], n)), UL(t[TOT_RELIEF]));
    O2N_INFO("frame pacing: the game's threads waited %lu.%lu ms a frame for service calls and "
             "%lu.%lu ms for the GPU or the screen (of the service's time %lu.%lu went to "
             "presents, %lu.%lu to sync polls)",
             TENTHS(ms10(t[TOT_WAIT_RPC], n)), TENTHS(ms10(t[TOT_WAIT_GPU], n)),
             TENTHS(ns_ms10(present_ns, n)), TENTHS(ns_ms10(t[TOT_NC + NC_SYNC_POLL], n)));
    if (g_nvn_present_game) {
        const uint64_t aside = t[TOT_PP_N];
        /* scripts/pacing.py reads the first figure. */
        O2N_INFO("frame pacing:   included there: %lu.%lu ms a frame until a window texture was "
                 "free (gpu_present_wait game, %lu.%lu waits); %lu.%lu presents a frame found no "
                 "swapchain image and went behind later work, for %lu.%lu ms each",
                 TENTHS(ms10(t[TOT_WIN_TICKS], n)), TENTHS(t[TOT_WIN_N] * 10 / n),
                 TENTHS(aside * 10 / n), TENTHS(aside ? ms10(t[TOT_PP_TICKS], aside) : 0));
    }
    O2N_INFO_LONG("frame pacing: a present took %lu.%lu ms a frame in the service: %lu.%lu for a "
                  "free swapchain image (there are %u), %lu.%lu for command memory, %lu.%lu in "
                  "dkQueuePresentImage, and the copy. Other submits waited %lu.%lu ms a frame for "
                  "command memory. A frame uses %lu KiB of it, from a ring of %u KiB on the first "
                  "queue and %u KiB on the others",
                  TENTHS(ns_ms10(present_ns, n)), TENTHS(ms10(t[TOT_ACQUIRE], n)), g_sc_nimg,
                  TENTHS(ms10(t[TOT_PRING], n)), TENTHS(ms10(t[TOT_QPRESENT], n)),
                  TENTHS(ms10(t[TOT_RINGWAIT] - t[TOT_PRING], n)),
                  UL(t[TOT_RING] * (RING_SLICE >> 10) / n), RING_SLICES * RING_SLICE >> 10,
             RING_SLICES_SMALL * RING_SLICE >> 10);
    O2N_INFO("frame pacing: each frame %lu.%lu ms went to reads of the RomFS, %lu.%lu ms to pauses "
             "for reclaims and %lu.%lu ms to the sleep of fps_limit",
             TENTHS(ms10(t[TOT_ROMFS], n)), TENTHS(ns_ms10(t[TOT_PAUSE_NS], n)),
             TENTHS(ms10(t[TOT_LIMIT], n)));
    if (o2n_nvn_present_pacing()) {
        static uint64_t ticks_last, presents_last;
        const uint64_t slept = grown_at(&ticks_last, &g_o2n_gfx.pace_ticks);
        const uint64_t paced = grown_at(&presents_last, &g_o2n_gfx.pace_presents);
        O2N_INFO("frame pacing: present pacing: %lu.%lu ms of that sleep a frame, behind %lu of "
                 "%lu presents; it is at %lu.%lu ms now, and was halved %lu times since the start",
                 TENTHS(ms10(slept, n)), UL(paced), UL(n),
                 TENTHS(__atomic_load_n(&g_o2n_gfx.pace_now_us, __ATOMIC_RELAXED) / 100u),
                 UL(__atomic_load_n(&g_o2n_gfx.pace_backoffs, __ATOMIC_RELAXED)));
    }
}

/* The game's recorder and the memory it asks the game for. Game threads add
   these up. */
static void fp_recorder_log(uint64_t n)
{
    const uint64_t *t = g_fp.w.tot;
    const O2nNvnCbStats *s = &g_o2n_nvn_cb_stats;
    O2N_INFO("frame pacing: on the CPU the game's presenting thread needed %lu.%lu ms a frame, for "
             "everything between two presents but waits and the sleep of fps_limit",
             TENTHS(ms10(t[TOT_PCPU], n)));
    O2N_INFO_LONG("frame pacing: the game, in a frame: %lu.%lu SVC calls (of them ArbitrateLock "
                  "%lu.%lu, ArbitrateUnlock %lu.%lu, WaitForAddress %lu.%lu, SignalToAddress "
                  "%lu.%lu, SleepThread %lu.%lu), %lu.%lu recordings ended with %lu KiB of "
                  "records, and %lu.%lu calls of its memory callbacks (%lu.%lu more for control "
                  "memory) that took %lu.%lu ms, all threads together, the longest %lu.%lu ms",
                  TENTHS(t[TOT_SVC_ALL] * 10 / n), TENTHS(t[TOT_SVC] * 10 / n),
                  TENTHS(t[TOT_SVC + 1] * 10 / n), TENTHS(t[TOT_SVC + 2] * 10 / n),
                  TENTHS(t[TOT_SVC + 3] * 10 / n), TENTHS(t[TOT_SVC + 4] * 10 / n),
                  TENTHS(t[TOT_RECS] * 10 / n), UL((t[TOT_REC_BYTES] >> 10) / n),
                  TENTHS(t[TOT_CB_CMD] * 10 / n), TENTHS(t[TOT_CB_CTL] * 10 / n),
                  TENTHS(ms10(t[TOT_CB_TICKS], n)), TENTHS(ms10(g_fp.w.cb_max, 1)));
    if (g_o2n_nvn_cmd_remember) {
        static uint64_t raised_last, bytes_last;
        const uint64_t raised = grown_at(&raised_last, &s->raised);
        const uint64_t bytes = grown_at(&bytes_last, &s->raised_bytes);
        O2N_INFO("frame pacing: nvn_command_ask remember: %lu.%lu times a frame the first request "
                 "for command memory was for as much as the last round used, %lu bytes on average",
                 TENTHS(raised * 10 / n), UL(raised ? bytes / raised : 0));
    }
    if (g_o2n_nvn_cmd_spill || g_o2n_nvn_cmd_spill_alt) {
        static uint64_t spills_last, bytes_last, fails_last;
        const uint64_t spills = grown_at(&spills_last, &s->spills);
        const uint64_t bytes = grown_at(&bytes_last, &s->spill_bytes);
        const uint64_t fails = grown_at(&fails_last, &s->spill_fails);
        const bool on = __atomic_load_n(&g_o2n_nvn_cmd_spill, __ATOMIC_RELAXED);
        O2N_INFO_LONG("frame pacing: command memory (nvn_command_ask %s, %s in these frames): "
                      "%lu.%lu times a frame the runtime gave a block of its own and did not call "
                      "the game's memory callback, for %lu KiB of records a frame; %lu.%lu times "
                      "it had none. It holds %u blocks now, and held %u at most",
                      g_o2n_nvn_cmd_spill_alt ? "alternate" : "spill", on ? "on" : "off",
                      TENTHS(spills * 10 / n), UL((bytes >> 10) / n), TENTHS(fails * 10 / n),
                      __atomic_load_n(&g_spill_live, __ATOMIC_RELAXED),
                      __atomic_load_n(&g_spill_peak, __ATOMIC_RELAXED));
    }
    static uint64_t bad_last, zero_last;
    const uint64_t bad = grown_at(&bad_last, &s->call_fails);
    const uint64_t zero = grown_at(&zero_last, &s->call_zero);
    if (bad) {
        O2N_INFO("frame pacing: %lu times in these frames the game called or copied a command list "
                 "that does not exist, %lu times by handle 0, which stands for a recording without "
                 "an end",
                 UL(bad), UL(zero));
    }
    const uint64_t alone = g_fp.w.scpu_n;
    if (alone) {
        O2N_INFO_LONG("frame pacing: present gate: the presenting thread ran %lu.%lu ms for a "
                      "shown frame alone, which is one step of the game and its draw, from the "
                      "gate to the present (%lu groups). For %u groups in a row one frame fewer "
                      "would have fit in the refreshes with a quarter to spare; it takes %u",
                      TENTHS(ms10(g_fp.w.scpu, alone)), UL(alone), g_pg_ctl.spare,
                      g_pg_ctl.spare_need);
    }
}

/* Queued queue work (NvnPost). */
static void fp_post_log(uint64_t n)
{
    static uint64_t posts_last[5], sync_last, long_last, broken_last, ring_last, full_last,
        present_last, early_last, made_last, deferred_last, waited_last[NC_OPS];
    uint64_t posts[5];
    for (uint32_t i = 0; i < 5; i++) {
        posts[i] = grown_at(&posts_last[i], &g_nvn_post.stat.queued[i]) * 10 / n;
    }
    char buf[160];
    Text t = text_in(buf, sizeof(buf));
    for (uint32_t op = 0; op < NC_OPS; op++) {
        const uint64_t calls = grown(&waited_last[op], g_post_waited[op]);
        if (calls && text_room(&t, 40)) {
            text_add(&t, " %s %lu", op && k_nc_names[op] ? k_nc_names[op] : "other", UL(calls));
        }
    }
    const uint64_t early = grown(&early_last, g_post_early);
    const uint64_t made = grown(&made_last, g_post_early_made);
    const uint64_t deferred = grown(&deferred_last, g_post_deferred);
    const uint32_t queued_most =
        __atomic_exchange_n(&g_nvn_post.stat.presents_most, 0u, __ATOMIC_RELAXED);
    const uint32_t list_most = __atomic_exchange_n(&g_nvn_post.stat.longest, 0u, __ATOMIC_RELAXED);
    const uint64_t sync = grown_at(&sync_last, &g_nvn_post.stat.not_queued);
    const uint64_t too_long = grown_at(&long_last, &g_nvn_post.stat.too_long);
    const uint64_t broken = grown_at(&broken_last, &g_nvn_post.stat.broken);
    const uint64_t no_room = grown_at(&ring_last, &g_nvn_post.stat.no_room);
    const uint64_t full = grown_at(&full_last, &g_nvn_post.stat.full_waits);
    const uint64_t behind = grown_at(&present_last, &g_nvn_post.stat.present_waits);
    O2N_INFO_LONG("frame pacing: queue work the game does not wait for is %s: %lu.%lu submits, "
                  "%lu.%lu fences, %lu.%lu queue waits, %lu.%lu presents and %lu.%lu finalizes a "
                  "frame. The game did wait for %lu: %lu had a control list too long to copy, %lu "
                  "one that does not read as a list, %lu no room in the copy ring (the longest "
                  "copied has %u pieces). %lu waited for a free place. At most %u presents were "
                  "queued at once, %lu waited for one before. Answered ahead of the queue, in a "
                  "frame: %lu.%lu sync waits, %lu.%lu pool ranges and textures. %lu.%lu sync "
                  "waits a frame let later work run before the GPU passed their fence. Service "
                  "calls that waited for the queue:%s",
                  __atomic_load_n(&g_nvn_post.on, __ATOMIC_RELAXED) ? "on" : "off",
                  TENTHS(posts[0]), TENTHS(posts[1]), TENTHS(posts[2]), TENTHS(posts[3]),
                  TENTHS(posts[4]), UL(sync), UL(too_long), UL(broken), UL(no_room), list_most,
                  UL(full), queued_most, UL(behind), TENTHS(early * 10 / n), TENTHS(made * 10 / n),
                  TENTHS(deferred * 10 / n), t.len ? buf : " none");
}

/* Shader loads, and the thread that reads them ahead (g_pf). */
static void fp_loads_log(uint64_t n)
{
    const uint64_t *t = g_fp.w.tot;
    O2N_INFO("frame pacing: %lu shaders were loaded, in %lu.%lu ms a frame, of which %lu.%lu went "
             "to reading the shader pack; %lu GPU blocks were made, in %lu.%lu ms a frame. Since "
             "the start %lu of %lu loads found theirs loaded before (%u kept)",
             UL(t[TOT_LOAD_N]), TENTHS(ms10(t[TOT_LOAD], n)), TENTHS(ms10(t[TOT_LOAD_READ], n)),
             UL(t[TOT_BLOCKS]), TENTHS(ms10(t[TOT_BLOCK_TICKS], n)), UL(g_ld_reused), UL(g_ld_n),
             g_sh_table_n);
    const bool locked = g_pf.up; /* its thread runs */
    if (locked) {
        mutexLock(&g_pf.lock);
    }
    O2N_INFO_LONG("frame pacing: shaders read ahead since the start: %lu, and %lu reads that "
                  "failed; %lu loads had theirs ready, %lu waited for it (%lu ms in all), %lu "
                  "read it themselves. Not used: %lu dropped, %lu evicted, and %lu not read as "
                  "the runtime's heap was short",
                  UL(g_pf.asked), UL(g_pf.failed_reads), UL(g_pf.found), UL(g_pf.waited),
                  UL(fp_ms(g_pf.wait_ticks)), UL(g_pf.own), UL(g_pf.dropped), UL(g_pf.evicted),
                  UL(g_pf.heap_skips));
    if (g_pf.reads) {
        const uint64_t queued = armTicksToNs(g_pf.queue_ticks) / g_pf.reads / 1000u;
        const uint64_t reading = armTicksToNs(g_pf.read_ticks) / g_pf.reads / 1000u;
        O2N_INFO("frame pacing: the thread that reads ahead has read %lu shaders since the start; "
                 "on average one waited %lu.%03lu ms for its turn, and its read took %lu.%03lu ms",
                 UL(g_pf.reads), UL(queued / 1000), UL(queued % 1000), UL(reading / 1000),
                 UL(reading % 1000));
    }
    O2N_INFO("frame pacing: how long before its first load a shader was registered: %lu under 50 "
             "ms, %lu under 1 s, %lu under 10 s, %lu longer, and %lu not at all",
             UL(g_gap[0]), UL(g_gap[1]), UL(g_gap[2]), UL(g_gap[3]), UL(g_gap[4]));
    if (locked) {
        mutexUnlock(&g_pf.lock);
    }
}

/* The settings on "alternate" change, one at a time in a fixed order: the k-th
   of them every 2^k summaries, so that with several every combination of them
   has summaries of its own. This is at a present, so whole frames have one
   value. */
static void fp_alternate(uint32_t windows)
{
    const struct {
        bool alternates;
        bool *on;
    } s[] = {
        {g_barrier_l2_mode == O2N_BARRIER_L2_ALTERNATE, &g_barrier_l2},
        {g_clear_skip_mode == O2N_CLEAR_SKIP_ALTERNATE, &g_clear_skip},
        {g_target_barrier_mode == O2N_TARGET_BARRIER_ALTERNATE, &g_target_barrier},
        {g_sync_ahead_mode == O2N_SYNC_AHEAD_ALTERNATE, &g_sync_ahead},
        {g_render_cond_mode == O2N_RENDER_COND_ALTERNATE, &g_render_cond},
        /* Game threads read these: in the gate at a lock wait, in the
           recorder when a command buffer is out of memory. */
        {g_o2n_lock_spin_mode == O2N_LOCK_SPIN_ALTERNATE, &g_o2n_lock_spin_on},
        {g_o2n_nvn_cmd_spill_alt, &g_o2n_nvn_cmd_spill},
    };
    uint32_t every = 1;
    for (uint32_t i = 0; i < sizeof(s) / sizeof(s[0]); i++) {
        if (!s[i].alternates) {
            continue;
        }
        if (windows % every == 0) {
            __atomic_store_n(s[i].on, !*s[i].on, __ATOMIC_RELAXED);
            if (s[i].on == &g_clear_skip) {
                o2n_cs_reset(&g_cs);
            }
        }
        every *= 2;
    }
    /* And this at a frame fence. */
    if (g_fa_mode == O2N_FRAME_AHEAD_ALTERNATE && windows % every == 0) {
        __atomic_store_n(&g_nvn_fa.on, !g_nvn_fa.on, __ATOMIC_RELAXED);
    }
}

/* The next window starts: counts at 0. */
static void fp_window_next(void)
{
    static uint32_t windows;
    g_fp.hitches = 0;
    memset(&g_fp.w, 0, sizeof(g_fp.w));
    /* compute work and barriers, clears left out, vertex state, conditions */
    g_co_waited = g_co_cs = g_bc_calls = g_cs_skipped = 0;
    g_vs_sent = g_vs_repeats = g_rc_sets = 0;
    memset(g_cs_disarm, 0, sizeof(g_cs_disarm));
    memset(g_co_open, 0, sizeof(g_co_open));
    /* gpu_sync_ahead, gpu_frame_ahead */
    g_sa_answers = g_sa_settles = g_sa_ticks = 0;
    g_nvn_fa.settles = g_nvn_fa.settle_ticks = 0;
    memset(g_fa_settle_op, 0, sizeof(g_fa_settle_op));
    __atomic_store_n(&g_nvn_fa.later, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&g_nvn_fa.answers, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&g_nvn_fa.prev_waits, 0, __ATOMIC_RELAXED);
    fp_alternate(++windows);
}

/* The summary of the window. Tools parse these lines. */
static void fp_window_log(void)
{
    const FpWindow *w = &g_fp.w;
    const uint64_t n = w->frames;
    const uint64_t wall_ns = armTicksToNs(w->tick1 - w->tick0);
    if (w->gpu1 > w->gpu0 && wall_ns >= 1000000u) {
        g_fp.tpm = (w->gpu1 - w->gpu0) * 1000000u / wall_ns;
    }
    char lows[96];
    o2n_ft_text(&w->ft, lows, sizeof(lows));
    O2N_INFO("frame pacing: frames %lu-%lu: %lu.%lu ms between presents on average; under 20 ms "
             "%lu, 20-34 %lu, 34-50 %lu, 50-67 %lu, 67-100 %lu, 100-200 %lu, 200 or more %lu; %s",
             UL(w->first), UL(w->first + n - 1), TENTHS(ms10(w->cpu, n)), UL(w->hist[0]),
             UL(w->hist[1]), UL(w->hist[2]), UL(w->hist[3]), UL(w->hist[4]), UL(w->hist[5]),
             UL(w->hist[6]), lows);
    if (g_vpw.frames) {
        O2N_INFO("frame pacing: scene size (each frame's viewport with the most draws on render "
                 "targets with colour and depth, at least 320 wide) in %u frames: smallest %ux%u, largest %ux%u, last %ux%u",
                 g_vpw.frames, g_vpw.min.w, g_vpw.min.h, g_vpw.max.w, g_vpw.max.h, g_vpw.last.w,
                 g_vpw.last.h);
        memset(&g_vpw, 0, sizeof(g_vpw));
    }
    if (g_ts_mode == O2N_TS_NS) {
        static uint64_t done_last, lost_last, nocpu_last;
        const uint64_t done = grown(&done_last, g_ts_done);
        const uint64_t lost = grown(&lost_last, g_ts_lost);
        const uint64_t nocpu = grown(&nocpu_last, g_ts_nocpu);
        if (done || lost || nocpu) {
            O2N_INFO("frame pacing: %lu timestamps of GPU reports were turned into nanoseconds for "
                     "the game; %lu stayed as they were as the CPU cannot reach them, %lu as the "
                     "GPU was late",
                     UL(done), UL(nocpu), UL(lost));
        }
    }
    fp_samples_log();
    fp_gate_log();
    fp_steps_log();
    fp_scene_log();
    fp_replay_log(n);
    fp_busy_log(n);
    fp_waits_log(n);
    fp_recorder_log(n);
    fp_cpu_log(n);
    fp_post_log(n);
    uint32_t mhz[3];
    fp_clocks(mhz);
    if (mhz[0] || mhz[1] || mhz[2]) {
        O2N_INFO("frame pacing: clock speeds at the moment: CPU %u MHz, GPU %u MHz, memory %u MHz "
                 "(chosen by the system or a clock tool; two runs compare only if these agree)",
                 mhz[0], mhz[1], mhz[2]);
    }
    fp_loads_log(n);
    o2n_up_window_log(n);
    fp_pass_log(n);
    oq_log();
    fp_texel_sites_log(n);
    fp_window_next();
}

/* --- the scene GPU time (game.ini scene_gpu_time): service thread -------- */

static uint64_t max_u64(uint64_t a, uint64_t b)
{
    return a > b ? a : b;
}

/* What a resolution controller is told of a shown frame (or, with the present
   gate, of its group): its load, as time in a 60 Hz refresh, so that a frame
   that needs all of the rate aimed for reads as a full refresh.
     The load is the GPU's time and a rest. Games wait for the GPU in every
   frame, so their own work and the replay come on top of its time, and by the
   GPU alone a scene would keep its full size while frames are late. The rest
   can be seen only when a frame is late: then all of took_us (present to
   present without the fps_limit sleep and the waits for the display) was
   work. It counts up to half a budget, or one slow frame would shrink the
   scene to nothing. Frames in time wait for the display and tell nothing, and
   the rest fades by 1/32 with each (half in about 22 frames); slower, and one
   late frame every few seconds would keep the scene small.
     More than three budgets is a hitch, from loading or new shaders, and
   changes nothing. */
static uint64_t g_sgt_rest_us;

/* The rest after a frame of the budget: up to a quarter of the way to what a
   late one shows of it, down with one in time. */
static uint64_t sgt_rest(uint64_t rest, uint64_t budget_us, uint64_t gpu_us, uint64_t took_us)
{
    if (took_us <= budget_us + budget_us / 16) {
        return rest - (rest + 31) / 32;
    }
    g_sgt.late++;
    const uint64_t shown = took_us > gpu_us ? took_us - gpu_us : 0, most = budget_us / 2;
    return (3 * rest + (shown < most ? shown : most) + 3) / 4;
}

/* Frame r was on the GPU for gpu_us, and took took_us less what it waited. */
static void sgt_note(uint64_t r, uint64_t gpu_us, uint64_t took_us)
{
    const uint32_t fps = sgt_fps_now();
    if (!fps || !gpu_us) {
        return;
    }
    const uint64_t budget_us = 1000000u / fps;
    if ((gpu_us > took_us ? gpu_us : took_us) > 3 * budget_us) {
        g_sgt.hitches++;
        return;
    }
    g_sgt_rest_us = sgt_rest(g_sgt_rest_us, budget_us, gpu_us, took_us);
    const uint64_t load_us = gpu_us + g_sgt_rest_us;
    const uint64_t ns = load_us * 1000u * fps / 60u * 100u / g_nvn_gpu_time.aim;
    __atomic_store_n(&g_nvn_gpu_time.ns, ns, __ATOMIC_RELEASE);
    __atomic_store_n(&g_nvn_gpu_time.of, r, __ATOMIC_RELEASE); /* after the figure it is of */
    g_sgt.n++;
    g_sgt.sum_us += gpu_us;
    g_sgt.max_us = max_u64(g_sgt.max_us, gpu_us);
    g_sgt.rest_us += g_sgt_rest_us;
    if (g_sgt.logged) {
        return;
    }
    g_sgt.logged = true;
    O2N_INFO("NVN: scene GPU time: each shown frame's GPU time goes to the %s resolution "
             "controller now. The first is %lu.%lu ms, where fps_limit %u leaves %lu.%lu ms, "
             "and is passed on as %lu.%lu ms of a 60 Hz refresh",
             g_nvn_live.on ? "runtime's" : "game's", TENTHS(gpu_us / 100), fps,
             TENTHS(budget_us / 100), TENTHS(ns / 100000));
}

/* --- the present gate's k (o2n/pgate.h): service thread ------------------- */

/* A shown frame, in microseconds. */
typedef struct {
    uint64_t took;  /* since the shown frame before */
    uint64_t gpu;   /* 0: not known */
    uint64_t cpu;   /* the presenting thread */
    uint64_t alone; /* the part of that in the shown frame itself, 0: not known */
    uint64_t replay;
} GateFrame;

/* The controller sees what a group of this many frames needs, and what one of
   a frame fewer would. Every frame of a group takes a step of the game on the
   presenting thread, so the smaller group saves one step there; the GPU and
   the replay do next to nothing for a frame not shown. */
static void pgate_note(uint32_t group, const GateFrame *f)
{
    if (!g_pg_ctl_up) {
        g_pg_ctl_up = true;
        o2n_pgate_ctl_init(&g_pg_ctl, g_o2n_gfx.fps_limit, g_nvn_gate.k_max);
    }
    const uint32_t at = group < O2N_PGATE_KMAX ? group : O2N_PGATE_KMAX;
    g_pg_groups[at]++;
    uint64_t need = 0, fewer = 0; /* unknown without the GPU's part */
    if (f->gpu) {
        need = max_u64(f->gpu, max_u64(f->cpu, f->replay));
        fewer = need;
        if (group >= 2 && f->alone && f->alone <= f->cpu) {
            const uint64_t step = (f->cpu - f->alone) / (group - 1u);
            fewer = max_u64(f->gpu, max_u64(f->alone + step * (group - 2u), f->replay));
        }
    }
    const uint32_t was = g_pg_ctl.k;
    const uint32_t k = o2n_pgate_ctl_note_fewer(&g_pg_ctl, group, f->took, need, fewer);
    if (k == was) {
        return;
    }
    __atomic_store_n(&g_nvn_gate.k, k, __ATOMIC_RELEASE);
    static uint32_t lines;
    if (lines < 16) {
        lines++;
        O2N_INFO("NVN: present gate: from 1 frame in %u shown to 1 in %u. A shown frame took "
                 "%lu.%lu ms, for %u refresh(es): %lu.%lu ms on the GPU (0: not known), %lu.%lu "
                 "ms on the presenting thread, %lu.%lu ms of replay",
                 was, k, TENTHS(f->took / 100), group, TENTHS(f->gpu / 100), TENTHS(f->cpu / 100),
                 TENTHS(f->replay / 100));
    }
}

/* The lines of a long frame: b, after a, with d the totals between their
   presents. busy is its GPU ticks if they could be read. */
static void fp_long_frame_log(const FpFrame *a, const FpFrame *b, const uint64_t *d, bool read,
                              uint64_t busy, uint32_t timed)
{
    const unsigned long r = UL(b->no);
    const uint64_t *op_ns = &d[TOT_NC];
    uint64_t service = 0;
    uint32_t top;
    for (uint32_t op = 0; op < NC_OPS; op++) {
        service += op_ns[op];
    }
    fp_top_ops(op_ns, &top, 1);
    O2N_INFO("frame pacing: frame %lu took %lu ms: GPU time %s%lu.%lu %s (from %u timed submits), "
             "the service thread %lu ms, for the most part at %s (%lu ms), and the present %lu ms",
             r, UL(fp_ms(b->tick - a->tick)), read ? "" : "unread ",
             TENTHS(read ? fp_gpu_x10(busy) : 0), g_fp.tpm ? "ms" : "kticks", timed,
             UL(service / 1000000u), fp_op_name(top),
             UL(top < NC_OPS ? op_ns[top] / 1000000u : 0), UL(op_ns[NC_PRESENT] / 1000000u));
    O2N_INFO_LONG("frame pacing: frame %lu: the game's threads waited %lu ms for service calls "
                  "(%lu ms for one) and %lu ms for the GPU or the display; %lu GPU blocks were "
                  "mapped; lazy memory had %lu faults, %lu reclaim pauses, %lu starvation relief "
                  "pauses and %lu compressed chunks to bring back (%lu ms)",
                  r, UL(fp_ms(d[TOT_WAIT_RPC])), UL(fp_ms(b->wait_max)), UL(fp_ms(d[TOT_WAIT_GPU])),
                  UL(d[TOT_BLOCKS]), UL(d[TOT_FAULTS]), UL(d[TOT_PAUSES]), UL(d[TOT_RELIEF]),
                  UL(d[TOT_ZBACK]), UL(d[TOT_ZBACK_NS] / 1000000u));
    O2N_INFO_LONG("frame pacing: frame %lu, to uptime %lu ms: the service thread was %lu ms "
                  "without a swapchain image, %lu ms in dkQueuePresentImage and %lu ms without "
                  "command memory; reclaim paused threads for %lu ms, the fps_limit sleep took "
                  "%lu ms, and %lu RomFS reads %lu ms",
                  r, UL(fp_ms(b->tick)), UL(fp_ms(d[TOT_ACQUIRE])), UL(fp_ms(d[TOT_QPRESENT])),
                  UL(fp_ms(d[TOT_RINGWAIT])), UL(d[TOT_PAUSE_NS] / 1000000u),
                  UL(fp_ms(d[TOT_LIMIT])), UL(d[TOT_ROMFS_READS]), UL(fp_ms(d[TOT_ROMFS])));
    if (b->ipc_long) {
        char service_name[O2N_IPC_NAME_MAX];
        o2n_ipc_handle_name(b->ipc_handle, service_name, sizeof(service_name));
        O2N_INFO("frame pacing: frame %lu: a game thread waited up to %lu.%lu ms for one service "
                 "request (%s, command %u)",
                 r, TENTHS(ms10(b->ipc_long, 1)), service_name, (unsigned)b->ipc_cmd);
    }
    /* A frame can be long with the GPU, the service thread and the memory all
       quiet: then it is in the game's threads. */
    char line[O2N_LOG_LINE_MAX];
    Text t = text_in(line, sizeof(line));
    text_add(&t, "frame pacing: frame %lu: what the threads that led the last report ran in it (id "
                 "ms):",
             r);
    uint32_t listed = 0;
    for (uint32_t i = 0; i < FP_FRAME_TOP; i++) {
        if (g_fp_top[i].h && a->topc[i] && b->topc[i] >= a->topc[i]) {
            text_add(&t, "%s %lu %lu", listed++ ? "," : "", UL(g_fp_top[i].id),
                     UL(fp_ms(b->topc[i] - a->topc[i])));
        }
    }
    if (listed) {
        O2N_INFO("%s", line);
    }
    O2N_INFO("frame pacing: frame %lu: it saw the start of %lu urgent memory passes, %lu of them "
             "because a map failed or a thread was out of memory",
             r, UL(d[TOT_URGENT]), UL(d[TOT_URGENT_WAITED]));
    if (g_serialize) {
        O2N_INFO("frame pacing: frame %lu: gpu_serialize made %lu waits (%lu ms) for queues with "
                 "work since the wait before and %lu (%lu ms) for queues without; %lu queues were "
                 "passed over, as they wait for an event",
                 r, UL(d[TOT_SER_SENT_N]), UL(fp_ms(d[TOT_SER_SENT])), UL(d[TOT_SER_IDLE_N]),
                 UL(fp_ms(d[TOT_SER_IDLE])), UL(d[TOT_SER_SKIPS]));
    }
    O2N_INFO("frame pacing: frame %lu: it loaded %lu shaders in %lu ms (reading the pack took %lu "
             "ms of that) and made %lu GPU blocks in %lu ms",
             r, UL(d[TOT_LOAD_N]), UL(fp_ms(d[TOT_LOAD])), UL(fp_ms(d[TOT_LOAD_READ])),
             UL(d[TOT_BLOCKS]), UL(fp_ms(d[TOT_BLOCK_TICKS])));
    O2N_INFO_LONG("frame pacing: frame %lu: %lu SVC calls of the game (among them ArbitrateLock "
                  "%lu, ArbitrateUnlock %lu, WaitForAddress %lu, SignalToAddress %lu, SleepThread "
                  "%lu); %lu recordings ended with %lu KiB of records; %lu calls of its memory "
                  "callbacks (%lu for command memory, %lu for control memory) took %lu ms, all "
                  "threads together, the longest %lu ms",
                  r, UL(d[TOT_SVC_ALL]), UL(d[TOT_SVC]), UL(d[TOT_SVC + 1]), UL(d[TOT_SVC + 2]),
                  UL(d[TOT_SVC + 3]), UL(d[TOT_SVC + 4]), UL(d[TOT_RECS]),
                  UL(d[TOT_REC_BYTES] >> 10), UL(d[TOT_CB_CMD] + d[TOT_CB_CTL]),
                  UL(d[TOT_CB_CMD]), UL(d[TOT_CB_CTL]), UL(fp_ms(d[TOT_CB_TICKS])),
                  UL(fp_ms(b->cb_max)));
    /* The probes from a few frames earlier on, if the ring has them: what made
       the frame long may have happened just before it. */
    const FpFrame *from = &g_fp.f[(b->no - FP_PROBE_BACK) % FP_RING];
    if (b->no <= FP_PROBE_BACK || !from->valid || from->no != b->no - FP_PROBE_BACK) {
        from = a;
    }
    uint64_t probes[O2N_PROBE_SLOTS];
    for (uint32_t i = 0; i < O2N_PROBE_SLOTS; i++) {
        probes[i] = b->probe[i] - from->probe[i];
    }
    char hits[640];
    fp_probe_list(probes, NULL, hits, sizeof(hits));
    if (hits[0]) {
        O2N_INFO_LONG("frame pacing: frame %lu: in this frame and %lu before it these probes were "
                      "hit: %s",
                      r, UL(b->no - from->no - 1), hits);
    }
}

/* A frame's GPU time. */
typedef struct {
    uint64_t busy, first, end; /* GPU ticks */
    uint32_t timed;            /* submits */
    bool read;                 /* the GPU had written all of it */
} FpGpu;

/* Reads the marks of frame b into the pass table and the window's gaps. */
static void fp_read_marks(const FpFrame *b, FpGpu *g)
{
    static uint64_t ts[FP_MARKS_DIAG], values[O2N_PT_CTRS][FP_MARKS_DIAG];
    const uint32_t slot = (uint32_t)(b->no % FP_RING), n = b->marks;
    const uint64_t *counters[O2N_PT_CTRS];
    /* The counters count if the GPU wrote them up to the last mark; frames
       without pass timestamps have none. */
    bool counted = n != 0;
    for (uint32_t c = 0; c < O2N_PT_CTRS; c++) {
        counters[c] = values[c];
        counted =
            counted && g_fp.marks.cpu[((c + 1) * FP_RING + slot) * g_fp.cap + n - 1].ts != 0;
    }
    const volatile FpMark *m = g_fp.marks.cpu + slot * g_fp.cap;
    for (uint32_t i = 0; i < n; i++) {
        ts[i] = m[i].ts;
    }
    for (uint32_t c = 0; counted && c < O2N_PT_CTRS; c++) {
        m += FP_RING * g_fp.cap;
        for (uint32_t i = 0; i < n; i++) {
            values[c][i] = m[i].value;
        }
    }
    FpWindow *w = &g_fp.w;
    g->read = o2n_pt_charge(&g_fp.pt, ts, g_fp.kind[slot], g_fp.shape[slot], n,
                            counted ? counters : NULL, &g->busy, &g->end, &g->timed);
    if (!g->read || !g->timed) {
        w->late++;
        g_fp.gap_r = 0;
        return;
    }
    uint64_t split, split_un, submit;
    o2n_pt_gaps(ts, g_fp.kind[slot], g_fp.from[slot], n, &split, &split_un, &submit, &g->first);
    w->gap_n++;
    w->gap_split += split;
    w->gap_split_un += split_un;
    w->gap_submit += submit;
    if (g_fp.gap_r && g_fp.gap_r + 1 == b->no && g_fp.gap_end && g->first >= g_fp.gap_end) {
        w->edge_n++;
        w->gap_edge += g->first - g_fp.gap_end;
    }
    g_fp.gap_r = b->no;
    g_fp.gap_end = g->end;
    const uint32_t with = fp_control(b->no) ? 0 : 1;
    w->with_frames[with]++;
    w->with_busy[with] += g->busy;
    w->busy += g->busy;
    if (!w->gpu0) {
        w->gpu0 = g->end;
        w->tick0 = b->tick;
    }
    w->gpu1 = g->end;
    w->tick1 = b->tick;
    const int64_t behind = (int64_t)o2n_gpu_ticks_to_ns(g->end) - (int64_t)armTicksToNs(b->tick);
    if (!w->clk_n || behind < w->clk_min) {
        w->clk_min = behind;
    }
    if (!w->clk_n || behind > w->clk_max) {
        w->clk_max = behind;
    }
    w->clk_n++;
    if (nvn_ft_active()) {
        /* The frame trace: did a traced frame wait for the GPU? */
        const uint64_t gpu = fp_gpu_us(g->busy);
        const uint64_t age = armTicksToNs(armGetSystemTick() - b->tick) / 1000u;
        nvn_ft_service(NVN_FT_SV_FRAME, gpu < UINT32_MAX ? (uint32_t)gpu : UINT32_MAX,
                       age < UINT32_MAX ? (uint32_t)age : UINT32_MAX);
    }
}

/* Frame r, FP_LAG presents after its own. */
static void fp_read(uint64_t r)
{
    const FpFrame *a = &g_fp.f[(r - 1) % FP_RING], *b = &g_fp.f[r % FP_RING];
    if (!a->valid || a->no != r - 1 || !b->valid || b->no != r) {
        return;
    }
    FpWindow *w = &g_fp.w;
    uint64_t d[TOT_COUNT];
    for (uint32_t i = 0; i < TOT_COUNT; i++) {
        d[i] = b->tot[i] - a->tot[i];
        w->tot[i] += d[i];
    }
    for (uint32_t i = 0; i < O2N_PROBE_SLOTS; i++) {
        const uint32_t hits = b->probe[i] - a->probe[i];
        w->probe[i] += hits;
        w->probe_frames[i] += hits != 0;
    }
    if (!w->frames++) {
        w->first = r;
    }
    const uint64_t took = b->tick - a->tick, took_ns = armTicksToNs(took), ms = fp_ms(took);
    w->cpu += took;
    w->cb_max = max_u64(w->cb_max, b->cb_max);
    w->l2_frames += b->l2;
    w->cs_frames += b->cs;
    w->tb_frames += b->tb;
    w->hist[ms < 20 ? 0 : ms < 34 ? 1 : ms < 50 ? 2 : ms < 67 ? 3 : ms < 100 ? 4 : ms < 200 ? 5
                                                                                           : 6]++;
    o2n_ft_add(&w->ft, took_ns);
    o2n_ft_add(&g_ft_all, took_ns);

    FpGpu gpu;
    fp_read_marks(b, &gpu);
    /* A frame that filled its marks lost the later ones: its GPU time is not
       all of it. */
    const bool timed = gpu.read && gpu.timed, whole = b->marks + 2 <= g_fp.cap;
    const uint64_t gpu_us = timed && whole ? fp_gpu_us(gpu.busy) : 0;
    if (g_nvn_gpu_time.fps && timed) {
        if (whole) {
            const uint64_t idle = d[TOT_LIMIT] + d[TOT_ACQUIRE] + d[TOT_QPRESENT];
            sgt_note(r, gpu_us, armTicksToNs(took > idle ? took - idle : 0) / 1000u);
        } else {
            g_sgt.full++;
        }
    }
    if (b->group) {
        if (d[TOT_SCPU]) {
            w->scpu += d[TOT_SCPU];
            w->scpu_n++;
        }
        /* The replay: the service thread's calls without its waits. */
        uint64_t service_us = 0;
        for (uint32_t op = 0; op < NC_OPS; op++) {
            service_us += d[TOT_NC + op];
        }
        service_us /= 1000u;
        const uint64_t wait_us =
            armTicksToNs(d[TOT_ACQUIRE] + d[TOT_RINGWAIT] + d[TOT_QPRESENT]) / 1000u;
        const GateFrame f = {
            .took = took_ns / 1000u,
            .gpu = gpu_us,
            .cpu = armTicksToNs(d[TOT_PCPU]) / 1000u,
            .alone = armTicksToNs(d[TOT_SCPU]) / 1000u,
            .replay = service_us > wait_us ? service_us - wait_us : 0,
        };
        pgate_note(b->group, &f);
    }
    if (ms >= FP_HITCH_MS && g_fp.hitches < FP_HITCH_LINES) {
        g_fp.hitches++;
        fp_long_frame_log(a, b, d, gpu.read, gpu.busy, gpu.timed);
    }
    if (w->frames >= FP_WINDOW) {
        fp_window_log();
    }
}

/* All the totals as they are now. */
static void fp_totals(uint64_t t[TOT_COUNT])
{
    uint64_t bytes;
    t[TOT_WAIT_GPU] = __atomic_load_n(&g_nvn_waited.ticks[0], __ATOMIC_RELAXED);
    t[TOT_WAIT_RPC] = __atomic_load_n(&g_nvn_waited.ticks[1], __ATOMIC_RELAXED);
    t[TOT_FAULTS] = __atomic_load_n(&g_o2n_commit.faults, __ATOMIC_RELAXED);
    t[TOT_BLOCKS] = g_nvn_blocks_made;
    t[TOT_BLOCK_TICKS] = g_blk_ticks;
    t[TOT_PAUSES] = o2n_reclaim_pauses();
    t[TOT_PAUSE_NS] = o2n_reclaim_pause_ns();
    t[TOT_URGENT] = o2n_reclaim_urgent_passes();
    t[TOT_URGENT_WAITED] = o2n_reclaim_waited_passes();
    o2n_zram_back_totals(&t[TOT_ZBACK], &t[TOT_ZBACK_NS]);
    t[TOT_RELIEF] = o2n_stall_relief_pauses();
    t[TOT_ACQUIRE] = g_acquire_ticks;
    t[TOT_QPRESENT] = g_qpresent_ticks;
    t[TOT_RINGWAIT] = g_ringwait_ticks;
    t[TOT_PRING] = g_pring_ticks;
    t[TOT_RING] = g_ring_taken;
    t[TOT_ROMFS] = o2n_romfs_io_ticks();
    o2n_romfs_io_stats(&t[TOT_ROMFS_READS], &bytes);
    t[TOT_LIMIT] = __atomic_load_n(&g_o2n_gfx.limit_ticks, __ATOMIC_RELAXED);
    t[TOT_SER_IDLE] = g_ser_ticks[0];
    t[TOT_SER_SENT] = g_ser_ticks[1];
    t[TOT_SER_IDLE_N] = g_ser_waits[0];
    t[TOT_SER_SENT_N] = g_ser_waits[1];
    t[TOT_SER_SKIPS] = g_ser_skips;
    t[TOT_PCPU] = __atomic_load_n(&g_o2n_gfx.present_cpu, __ATOMIC_RELAXED);
    t[TOT_SCPU] = __atomic_load_n(&g_o2n_gfx.present_show_cpu, __ATOMIC_RELAXED);
    t[TOT_WIN_N] = __atomic_load_n(&g_nvn_waited.windows, __ATOMIC_RELAXED);
    t[TOT_WIN_TICKS] = __atomic_load_n(&g_nvn_waited.window_ticks, __ATOMIC_RELAXED);
    t[TOT_PP_N] = g_pp_count;
    t[TOT_PP_TICKS] = g_pp_ticks;
    t[TOT_LOAD] = g_ld_ticks;
    t[TOT_LOAD_READ] = g_ld_read_ticks;
    t[TOT_LOAD_N] = g_ld_n;
    const O2nNvnCbStats *s = &g_o2n_nvn_cb_stats;
    t[TOT_CB_CMD] = __atomic_load_n(&s->calls[O2N_NVN_OUT_OF_COMMAND_MEMORY], __ATOMIC_RELAXED);
    t[TOT_CB_CTL] = __atomic_load_n(&s->calls[O2N_NVN_OUT_OF_CONTROL_MEMORY], __ATOMIC_RELAXED);
    t[TOT_CB_TICKS] = __atomic_load_n(&s->ticks, __ATOMIC_RELAXED);
    t[TOT_RECS] = __atomic_load_n(&s->recordings, __ATOMIC_RELAXED);
    t[TOT_REC_BYTES] = __atomic_load_n(&s->bytes, __ATOMIC_RELAXED);
    t[TOT_SVC_ALL] = __atomic_load_n(&g_o2n_gate_stats.svc_calls, __ATOMIC_RELAXED);
    for (uint32_t i = 0; i < FP_SVC_KINDS; i++) {
        t[TOT_SVC + i] =
            __atomic_load_n(&g_o2n_gate_stats.svc_by_num[k_fp_svc[i]], __ATOMIC_RELAXED);
    }
    memcpy(&t[TOT_NC], g_nc_ns, sizeof(g_nc_ns));
}

/* The report's block, at the first present. Only the diagnostics setting has
   enough marks to need the large one. */
static bool fp_make(uint32_t qslot)
{
    g_fp.cap = g_o2n_gfx.diagnostics ? FP_MARKS_DIAG : FP_MARKS;
    if (!marks_make(&g_fp.marks, FP_REPORTS * FP_RING * g_fp.cap)) {
        O2N_ERR("NVN: frame pacing: there is no report, as there is no memory block for the GPU "
                "timestamps");
        g_fp.failed = true;
        return false;
    }
    o2n_pt_init(&g_fp.pt);
    O2N_INFO("NVN: frame pacing: measured on queue %u, with %s; every %u frames there is a "
             "summary, and a frame of %u ms or more has lines of its own (the first %u in each "
             "summary)",
             qslot,
             g_o2n_gfx.frame_timestamps
                 ? "GPU timestamps around each submit and at its render-target binds"
                 : "no GPU timestamps (GPU busy reads 0)",
             FP_WINDOW, FP_HITCH_MS, FP_HITCH_LINES);
    return true;
}

/* The present that ends frame f, on the CPU: all totals up to here. */
static void fp_note_present(FpFrame *f)
{
    f->tick = armGetSystemTick();
    f->no = g_fp.frame;
    fp_totals(f->tot);
    f->wait_max = __atomic_exchange_n(&g_nvn_waited.longest, 0, __ATOMIC_RELAXED);
    f->cb_max = __atomic_exchange_n(&g_o2n_nvn_cb_stats.ticks_max, 0, __ATOMIC_RELAXED);
    o2n_ipc_frame_longest(&f->ipc_long, &f->ipc_handle, &f->ipc_cmd);
    for (uint32_t i = 0; i < FP_FRAME_TOP; i++) {
        const Handle h = g_fp_top[i].h;
        const bool known = h && thread_ticks(h, &f->topc[i]);
        f->topc[i] = known ? f->topc[i] : 0;
    }
    memset(f->probe, 0, sizeof(f->probe));
    (void)o2n_probe_hits(f->probe, O2N_PROBE_SLOTS);
    f->tb = g_target_barrier;
    f->cs = g_clear_skip;
    f->l2 = g_barrier_l2;
    /* A frame of several steps of the game is no group of the gate's: its
       times say nothing about k. */
    f->group = g_present_steps ? 0 : g_present_group;
    f->valid = true;
}

/* The next frame begins: its place in the ring is emptied of the frame that
   had it. Only that one's marks are not 0 there: clearing all would be 86 KiB
   of uncached memory a frame with the diagnostics setting. */
static void fp_next_frame(void)
{
    g_fp.frame++;
    __atomic_store_n(&g_nvn_gpu_time.next, g_fp.frame, __ATOMIC_RELEASE);
    /* What it does before it binds targets (the game's report at the start of
       the GPU's work, its texture pool) is not the last pass's. A draw before
       a bind still goes to the bound targets (rt_cur). */
    g_fp.cur = O2N_PT_NONE;
    ds_begin();
    FpFrame *const f = fp_cur();
    const uint32_t used = f->marks < g_fp.cap ? f->marks : g_fp.cap;
    const uint32_t slot = (uint32_t)(g_fp.frame % FP_RING);
    f->valid = false;
    f->no = g_fp.frame;
    f->marks = 0;
    for (uint32_t report = 0; report < FP_REPORTS; report++) {
        marks_clear(&g_fp.marks, (report * FP_RING + slot) * g_fp.cap, used);
    }
}

/* A present of the game's: its frame ends here. */
static void fp_present(uint32_t qslot)
{
    vp_scene_frame();
    const bool up = !g_fp.failed && (g_fp.marks.cpu || fp_make(qslot));
    if (!up) {
        return;
    }
    if (g_fp.q != qslot) { /* the frames in the ring are another queue's */
        for (uint32_t i = 0; i < FP_RING; i++) {
            g_fp.f[i].valid = false;
        }
        g_fp.open = false;
        g_fp.cur = O2N_PT_NONE;
        g_fp.q = qslot;
    }
    fp_note_present(fp_cur());
    if (g_fp.frame > FP_LAG) { /* the GPU is through with that one, as a rule */
        const uint64_t done = g_fp.frame - FP_LAG;
        fp_read(done);
        oq_read(done);
    }
    ds_read();
    fp_next_frame();
}

/* Has the GPU passed the fence? With 1 us to wait and not 0, as deko3d looks
   for queue errors only in waits that have a time. */
static bool fence_passed(DkFence *f)
{
    return dkFenceWait(f, 1000) == DkResult_Success;
}

/* The game goes to the background: the summary of what there is, unless it is
   too little. */
uint32_t o2n_nvn_window_flush(void *ctx)
{
    (void)ctx;
    const bool enough = !g_fp.failed && g_fp.w.frames >= FP_PARTIAL_MIN;
    if (enough) {
        O2N_INFO("frame pacing: as the game went to the background, here is the summary of the "
                 "%lu frames since the last",
                 UL(g_fp.w.frames));
        fp_window_log();
    }
    return 0;
}

/* The last records of every queue, and where the GPU stands. */
static void stall_dump(void)
{
    enum { BACK = 120 };
    for (uint32_t i = 0; i < FR_QUEUES; i++) {
        const NvnQueueHost *q = &g_nvn.queues[i];
        if (q->q && q->records) {
            fr_dump(i, q->records > BACK ? q->records - BACK : 1, q->records,
                    "what was replayed last when the stall was noticed");
        }
    }
    fp_stall_where();
    rb_stall_where();
}

/* What the game asked of NVN since the report before. */
static void health_calls(void)
{
    char buf[200];
    Text t = text_in(buf, sizeof(buf));
    for (uint32_t op = 0; op < NC_OPS; op++) {
        const uint64_t more = grown(&g_nc_seen[op], g_nc_calls[op]);
        if (more && text_room(&t, 40)) {
            text_add(&t, " %s %lu", k_nc_names[op] ? k_nc_names[op] : "?", UL(more));
        }
    }
    O2N_INFO("stall: what the game asked of NVN after the previous report:%s",
             t.len ? buf : " none");
}

static void health_queue(uint32_t i)
{
    const NvnQueueHost *const q = &g_nvn.queues[i];
    QueueRing *const ring = &g_rings[i];
    uint32_t held = 0;
    for (uint32_t s = 0; s < ring->nslices; s++) {
        held += ring->armed[s] && !fence_passed(&ring->fence[s]) ? 1 : 0;
    }
    O2N_INFO("stall: NVN queue %u: %lu submits with %lu records and %lu draws; the GPU has not "
             "passed %u of its command slices; deko3d queue %s",
             i + 1, UL(q->submits), UL(q->records), UL(q->draws), held,
             dkQueueIsInErrorState(q->q) ? "IN ERROR STATE (GPU fault)" : "not in error");
}

/* The game's syncs that have a fence, and those the GPU has not come to. */
static void health_syncs(void)
{
    char names[200];
    uint32_t with = 0, ahead = 0;
    Text t = text_in(names, sizeof(names));
    for (uint32_t i = 0; i < NVN_MAX_SYNCS; i++) {
        NvnSyncHost *const s = &g_nvn.syncs[i];
        if (!s->used || s->state != 1) {
            continue;
        }
        with++;
        if (fence_passed(&s->fence)) {
            continue;
        }
        ahead++;
        if (text_room(&t, 12)) {
            text_add(&t, " %u", i + 1);
        }
    }
    O2N_INFO("stall: of the game's NVN syncs %u have a fence, and the GPU has not come to %u of "
             "these%s%s", with, ahead, ahead ? ":" : "", names);
}

/* The graphics part of the watchdog's report. */
uint32_t o2n_nvn_health(void *ctx)
{
    (void)ctx;
    health_calls();
    if (!g_nvn.device_up) {
        O2N_INFO("stall: NVN: the game has no deko3d device");
        return 0;
    }
    for (uint32_t i = 0; i < NVN_MAX_QUEUES; i++) {
        if (g_nvn.queues[i].q) {
            health_queue(i);
        }
    }
    health_syncs();
    O2N_INFO("stall: deko3d errors since the start: %u", g_dk_errors);
    /* The report also comes at set times while the game runs well: the dump is
       for no present in 10 s, and once. */
    static bool dumped;
    const uint64_t last = dumped ? 0 : g_ovl.last_present;
    if (last && armTicksToNs(armGetSystemTick() - last) >= 10000000000ull) {
        dumped = true;
        stall_dump();
    }
    gpu_error_report();
    return 0;
}

/* --- a GPU channel that failed ---------------------------------------------------- */

/* A page fault, a bad method or a timeout kills the queue's GPU channel, but
   deko3d (release build, its own report compiled out) only says "out of
   memory" or "fail" later on. So the error is read from the channel itself:
   the NvGpuChannel DK_QUEUE_CHANNEL_OFFSET bytes into deko3d's Queue (0.5.0:
   Queue::checkError hands this + 0x18 to
   nvGpuChannelGetErrorNotification). */
static struct QueueFault {
    bool logged;         /* gpu_error_report wrote its report */
    uint64_t submit;     /* the submit before which the error was first seen, or 0 */
    uint64_t recs[2];    /* the records of the submit before that one */
    uint64_t last[2];    /* the records of the last submit */
    uint32_t behind;     /* the most lists the GPU was behind at a submit before any fault, */
    uint64_t behind_at;  /* and which submit: a report compares its own count with it */
} g_fault[NVN_MAX_QUEUES];

/* dq's channel, or NULL when it does not look like one that was set up. */
static NvGpuChannel *channel_of(DkQueue dq)
{
    NvGpuChannel *ch = dq ? (NvGpuChannel *)((uint8_t *)dq + DK_QUEUE_CHANNEL_OFFSET) : NULL;
    return ch && ch->base.has_init && ch->base.fd ? ch : NULL;
}

/* --- whose memory a GPU address is */

/* The next pool in use after slot *s (0 to start), NULL after the last. */
static const NvnPoolHost *next_pool(uint32_t *s)
{
    for (const uint32_t top = nvn_pools_top(); *s < top;) {
        const NvnPoolHost *h = &g_nvn.pools[(*s)++];
        if (h->used) {
            return h;
        }
    }
    return NULL;
}

/* The next texture slot after *s (0 to start) that ever had its block made,
   in use or not; NULL after the last. */
static const NvnTexHost *next_tex(uint32_t *s)
{
    while (*s < NVN_TEX_BLOCK * NVN_TEX_BLOCKS) {
        const NvnTexHost *t = nvn_tex_host(++*s);
        if (t) {
            return t;
        }
        *s += NVN_TEX_BLOCK - 1; /* no such block */
    }
    return NULL;
}

static bool in_span(uint64_t addr, uint64_t at, uint64_t size)
{
    return addr >= at && addr - at < size;
}

/* How far addr is outside [at, at + size). */
static uint64_t span_gap(uint64_t addr, uint64_t at, uint64_t size)
{
    return addr < at ? at - addr : addr - at < size ? 0 : addr - (at + size) + 1;
}

/* A finalized texture stays known until its slot is taken again. */
static const char *tex_state(const NvnTexHost *t)
{
    return !t->used ? "freed" : !t->ok ? "no image" : t->fini ? "finalized, kept" : "live";
}

/* Adds the textures (in any state) with storage in [lo, hi) of the pool, six
   at most: depth formats first, then the nearest to pool offset at. They tell
   what a block or an image mapping held. */
static void add_textures_there(Text *out, uint32_t pool, uint64_t lo, uint64_t hi, uint64_t at)
{
    enum { SHOWN = 6 };
    const uint64_t not_depth = 1ull << 62;
    struct {
        uint64_t rank;
        uint32_t slot;
    } best[SHOWN];
    uint32_t n = 0, all = 0, slot = 0;
    for (const NvnTexHost *t; (t = next_tex(&slot)) != NULL;) {
        const bool placed = t->pool == pool && t->bytes && t->poff >= 0;
        if (!placed || (uint64_t)t->poff >= hi || (uint64_t)t->poff + t->bytes <= lo) {
            continue;
        }
        const O2nNvnFormat *const f = o2n_nvn_format(t->format);
        all++;
        uint64_t rank = span_gap(at, (uint64_t)t->poff, t->bytes) & (not_depth - 1);
        rank |= f && (f->flags & O2N_FMT_DEPTH) ? 0 : not_depth;
        uint32_t i = n < SHOWN ? n++ : SHOWN;
        for (; i > 0 && best[i - 1].rank > rank; i--) {
            if (i < SHOWN) {
                best[i] = best[i - 1];
            }
        }
        if (i < SHOWN) {
            best[i].rank = rank;
            best[i].slot = slot;
        }
    }
    for (uint32_t i = 0; i < n && text_room(out, 150); i++) {
        const NvnTexHost *t = nvn_tex_host(best[i].slot);
        text_add(out,
                 "; that is in texture %u (%ux%u format 0x%x, +0x%lx, 0x%lx bytes, image "
                 "0x%lx+0x%lx, %s)",
                 best[i].slot, t->width, t->height, t->format, UL(t->poff), UL(t->bytes),
                 UL(tex_img_gpu(t)), UL(t->ibytes), tex_state(t));
    }
    if (!all) {
        text_add(out, "; no texture's storage there");
    } else if (all > SHOWN) {
        text_add(out, "; %u textures there in all", all);
    }
}

/* Each of these says what addr is when it knows it, and returns true then. */

static bool addr_in_texture(uint64_t addr, Text *out)
{
    uint32_t s = 0;
    for (const NvnTexHost *t; (t = next_tex(&s)) != NULL;) {
        if (t->used && in_span(addr, t->gpu, t->bytes)) {
            text_add(out, "texture %u (%ux%u format 0x%x, pool %u, +0x%lx of 0x%lx)", s, t->width,
                     t->height, t->format, t->pool, UL(addr - t->gpu), UL(t->bytes));
            return true;
        }
    }
    s = 0;
    for (const NvnTexHost *t; (t = next_tex(&s)) != NULL;) {
        const uint64_t img = tex_img_gpu(t);
        if (img && in_span(addr, img, t->ibytes)) {
            text_add(out,
                     "texture %u's image (%ux%u format 0x%x, in pool %u, its first level %u, %s), "
                     "0x%lx into its 0x%lx bytes",
                     s, t->width, t->height, t->format, t->pool, t->cut, tex_state(t),
                     UL(addr - img), UL(t->ibytes));
            return true;
        }
    }
    return false;
}

/* The runtime's own image mappings over a pool's blocks. */
static bool addr_in_image_mapping(uint64_t addr, Text *out)
{
    const uint64_t around = 0x200000;
    uint32_t s = 0;
    for (const NvnPoolHost *h; (h = next_pool(&s)) != NULL;) {
        uint64_t off = 0;
        const char *kind = o2n_nvn_ximg_find(h->ximg, addr, &off, false);
        if (kind) {
            text_add(out, "pool %u offset 0x%lx, by its %s image mapping at 0x%lx, in which no "
                          "image lies there",
                     s, UL(off), kind, UL(addr - off));
            add_textures_there(out, s, off > around ? off - around : 0, off + around, off);
            return true;
        }
        for (const NvnRange *e = h->part.list; e; e = e->next) {
            kind = o2n_nvn_ximg_find(e->ximg, addr, &off, false);
            if (kind) {
                text_add(out,
                         "pool %u, offset 0x%lx: the block's %s mapping for images at 0x%lx, which "
                         "covers 0x%lx..0x%lx (the plain one is at 0x%lx), at a place without an "
                         "image",
                         s, UL(e->lo + off), kind, UL(addr - off), UL(e->lo), UL(e->hi),
                         UL(e->gpu));
                add_textures_there(out, s, e->lo, e->hi, e->lo + off);
                return true;
            }
        }
    }
    return false;
}

static bool addr_in_pool(uint64_t addr, Text *out)
{
    uint32_t s = 0;
    for (const NvnPoolHost *h; (h = next_pool(&s)) != NULL;) {
        if (h->state == 1 && h->gpu && in_span(addr, h->gpu, h->size)) {
            text_add(out, "pool %u offset 0x%lx (whole-pool block)", s, UL(addr - h->gpu));
            return true;
        }
        for (const NvnRange *e = h->part.list; e; e = e->next) {
            if (in_span(addr, e->gpu, e->hi - e->lo)) {
                const uint64_t off = e->lo + (addr - e->gpu);
                text_add(out,
                         "pool %u, offset 0x%lx: a block for 0x%lx..0x%lx, at 0x%lx on the GPU, "
                         "where no texture is",
                         s, UL(off), UL(e->lo), UL(e->hi), UL(e->gpu));
                add_textures_there(out, s, e->lo, e->hi, off);
                return true;
            }
        }
    }
    /* On a Switch 2 the GPU also sees a pool at the CPU's own address
       (o2n/nvn_vmap.h), so a game may hand over a plain pointer in a command
       whose addresses the runtime does not move (nvn.c lists those it does). */
    s = 0;
    for (const NvnPoolHost *h; (h = next_pool(&s)) != NULL;) {
        uint64_t off;
        if (!(h->flags & NVN_POOL_VIRTUAL) &&
            o2n_cpuaddr_in_pool(addr, 1, (uint64_t)(uintptr_t)h->cpu, h->size, &off) ==
                O2N_CPUADDR_IN) {
            text_add(out, "a CPU pointer used on the GPU: pool %u's memory + 0x%lx", s, UL(off));
            return true;
        }
    }
    return false;
}

/* What was there and is gone: a finalized texture's storage, or a range
   o2n_nvn_gone_note was told of (the newest first). */
static bool addr_was_there(uint64_t addr, Text *out)
{
    static const char gone[] = "no texture or pool block now; ";
    uint32_t s = 0;
    for (const NvnTexHost *t; (t = next_tex(&s)) != NULL;) {
        if (!t->used && t->gpu && in_span(addr, t->gpu, t->bytes)) {
            text_add(out,
                     "%stexture %u was there (%ux%u format 0x%x, pool %u, +0x%lx of 0x%lx), "
                     "finalized",
                     gone, s, t->width, t->height, t->format, t->pool, UL(addr - t->gpu),
                     UL(t->bytes));
            return true;
        }
    }
    const uint32_t noted = g_gone_n;
    for (uint32_t back = 1; back <= noted && back <= GONE_N; back++) {
        const uint32_t i = (noted - back) % GONE_N;
        const uint64_t at = g_gone[i].gpu, size = g_gone[i].size;
        const uint32_t slot = g_gone[i].slot;
        if (!in_span(addr, at, size)) {
            continue;
        }
        const unsigned long off = UL(addr - at), ago = UL(submits_all() - g_gone[i].submits);
        if (slot == GONE_ANY) {
            text_add(out,
                     "%sthe runtime had a deko3d block of its own there (+0x%lx of 0x%lx), which "
                     "it destroyed %lu submits before",
                     gone, off, UL(size), ago);
        } else if (slot) {
            text_add(out,
                     "%spool %u had a GPU block there (+0x%lx of 0x%lx), which went away with it "
                     "%lu submits before",
                     gone, slot, off, UL(size), ago);
        } else {
            text_add(out,
                     "%sthe runtime had an image mapping there (+0x%lx of 0x%lx), which it removed "
                     "%lu submits before",
                     gone, off, UL(size), ago);
        }
        return true;
    }
    return false;
}

/* Never mapped: what lies nearest. A level that texture_size left out is
   just below its texture's image. */
static void addr_nearest(uint64_t addr, Text *out)
{
    text_add(out, "nothing the game made: memory of the runtime, or none at all");
    const NvnTexHost *tex = NULL;
    uint32_t tex_slot = 0, s = 0;
    uint64_t tex_gap = UINT64_MAX;
    for (const NvnTexHost *t; (t = next_tex(&s)) != NULL;) {
        const uint64_t img = t->used && t->ibytes ? tex_img_gpu(t) : 0;
        const uint64_t gap = img ? span_gap(addr, img, t->ibytes) : UINT64_MAX;
        if (gap < tex_gap) {
            tex_gap = gap;
            tex = t;
            tex_slot = s;
        }
    }
    if (!tex) {
        return;
    }
    uint32_t block_pool = 0;
    uint64_t block_gap = UINT64_MAX;
    struct {
        const char *kind;
        uint32_t pool;
        uint64_t gap, lo, hi;
    } map = {.gap = UINT64_MAX};
    s = 0;
    for (const NvnPoolHost *h; (h = next_pool(&s)) != NULL;) {
        uint64_t gap = 0;
        const char *kind = o2n_nvn_ximg_find(h->ximg, addr, &gap, true);
        if (kind && gap < map.gap) {
            map.kind = kind, map.pool = s, map.gap = gap, map.lo = 0, map.hi = h->size;
        }
        for (const NvnRange *e = h->part.list; e; e = e->next) {
            gap = span_gap(addr, e->gpu, e->hi - e->lo);
            if (gap < block_gap) {
                block_gap = gap;
                block_pool = s;
            }
            kind = o2n_nvn_ximg_find(e->ximg, addr, &gap, true);
            if (kind && gap < map.gap) {
                map.kind = kind, map.pool = s, map.gap = gap, map.lo = e->lo, map.hi = e->hi;
            }
        }
    }
    const uint64_t img = tex_img_gpu(tex);
    text_add(out,
             "; nearest texture image: texture %u (%ux%u format 0x%x, pool %u, levels from %u, "
             "image at 0x%lx) 0x%lx %s; nearest block (pool %u) 0x%lx away",
             tex_slot, tex->width, tex->height, tex->format, tex->pool, tex->cut, UL(img),
             UL(tex_gap), addr < img ? "below it" : "past its end", block_pool, UL(block_gap));
    if (map.kind) {
        text_add(out, "; nearest image mapping: pool %u's %s one over 0x%lx..0x%lx, 0x%lx away",
                 map.pool, map.kind, UL(map.lo), UL(map.hi), UL(map.gap));
    }
}

/* Where the CPU sees n bytes of GPU memory that lie in one block of a pool
   (over all of it or a part); NULL when they do not. */
static const uint8_t *gpu_cpu_any(uint64_t gpu, uint64_t n)
{
    const uint8_t *cpu = o2n_nvn_gpu_to_cpu(gpu, n);
    if (cpu) {
        return cpu;
    }
    /* A partial block, then: of the pool at that address, or of any one if
       that is not known (below 0). */
    const int slot = o2n_nvn_gpu_pool(gpu);
    const uint32_t first = slot > 0 ? (uint32_t)slot - 1 : 0;
    const uint32_t end = slot >= 0 ? (uint32_t)slot : nvn_pools_top();
    for (uint32_t i = first; i < end && !cpu; i++) {
        const NvnPoolHost *h = &g_nvn.pools[i];
        cpu = h->used && h->cpu ? pool_part_cpu(h, gpu, n) : NULL;
    }
    return cpu;
}

/* --- texture descriptors: the eight words of a Maxwell texture header (deko3d's
   DkImageDescriptor) */

static uint64_t tic_addr(const uint32_t *w)
{
    return (uint64_t)(w[2] & 0xFFFFu) << 32 | w[1];
}

/* The header's kind: 0 is a texel buffer. */
static uint32_t tic_kind(const uint32_t *w)
{
    return w[2] >> 21 & 7u;
}

static void tic_size(const uint32_t *w, uint32_t size[3])
{
    size[0] = (w[4] & 0xFFFFu) + 1;
    size[1] = (w[5] & 0xFFFFu) + 1;
    size[2] = (w[5] >> 16 & 0x3FFFu) + 1;
}

/* At most how many bytes the image spans: 16 a texel, rounded up to the
   largest blocks, and a third more for the mip chain. */
static uint64_t tic_span(const uint32_t *w)
{
    if (tic_kind(w) == 0) {
        const uint64_t last = (uint64_t)w[3] << 16 | (w[4] & 0xFFFFu);
        return (last + 1) * 16;
    }
    uint32_t size[3];
    tic_size(w, size);
    const uint64_t pitch = O2N_ALIGN_UP((uint64_t)size[0] * 16, 64ull);
    const uint64_t rows = O2N_ALIGN_UP((uint64_t)size[1], 256ull);
    const uint64_t slices = size[2] > 1 ? O2N_ALIGN_UP((uint64_t)size[2], 32ull) : 1;
    const uint64_t top = pitch * rows * slices;
    return top + top / 3;
}

/* The slot of the texture registered last under a descriptor's number, in
   the table of textures or of images; 0: none. */
static uint32_t reg_slot(bool image, uint32_t id)
{
    const NvnRegEntry *e = nvn_reg_find(image, id);
    return e ? e->slot : 0;
}

static void tic_log(uint32_t qi, uint32_t id, const uint32_t *w, const char *why)
{
    uint32_t texels[3];
    char words[8 * 9 + 1];
    tic_size(w, texels);
    for (uint32_t i = 0; i < 8; i++) {
        o2n_snprintf(words + 9 * i, sizeof(words) - 9 * i, " %08x", w[i]);
    }
    O2N_ERR("NVN:   queue %u texture descriptor %u %s: %ux%ux%u at 0x%lx (up to 0x%lx bytes), "
            "kind %u; last registered: texture %u, image %u; words%s",
            qi + 1, id, why, texels[0], texels[1], texels[2], UL(tic_addr(w)), UL(tic_span(w)),
            tic_kind(w), reg_slot(false, id), reg_slot(true, id), words);
}

/* One queue's bound descriptors after a page fault at addr. What a texture
   unit read is one whose image covers addr, or, for a fault at 0, one in use
   with image address 0. */
static void tic_scan_queue(uint32_t qi, uint64_t base, uint64_t ids, uint64_t addr)
{
    enum { LISTED = 6 }; /* of each kind */
    const uint32_t *w = (const uint32_t *)gpu_cpu_any(base, ids * 32);
    if (!w) {
        O2N_ERR("NVN:   no look at the texture descriptors of queue %u: 0x%lx (%lu of them) is not "
                "for the CPU",
                qi + 1, UL(base), UL(ids));
        return;
    }
    uint32_t used = 0, cover = 0, at_zero = 0, below_id = 0;
    uint64_t below = 0;
    for (uint32_t id = 0; id < ids; id++, w += 8) {
        const uint64_t img = tic_addr(w);
        if (!img) {
            const bool blank = !(w[0] | w[2] | w[3] | w[4] | w[5] | w[6] | w[7]);
            if (!blank && at_zero++ < LISTED) {
                tic_log(qi, id, w, "is used, yet its image is at address 0");
            }
            continue;
        }
        used++;
        if (img > addr) {
            continue;
        }
        if (addr - img < tic_span(w) && cover++ < LISTED) {
            tic_log(qi, id, w, "has the address of the fault in its image");
        }
        if (img >= below) {
            below = img;
            below_id = id;
        }
    }
    O2N_ERR("NVN:   queue %u has %lu texture descriptors at 0x%lx: %u are used, the images of %u "
            "cover the faulting address, those of %u are at 0; the last image that starts at or "
            "below it is of descriptor %u, at 0x%lx",
            qi + 1, UL(ids), UL(base), used, cover, at_zero, below_id, UL(below));
}

static void tic_scan_log(uint64_t addr)
{
    for (uint32_t qi = 0; qi < NVN_MAX_QUEUES; qi++) {
        const NvnQueueHost *q = &g_nvn.queues[qi];
        const uint64_t base = q->rs.bound.tex_pool[0], ids = q->rs.bound.tex_pool[1];
        uint32_t same = 0; /* the first queue with this pool */
        while (g_nvn.queues[same].rs.bound.tex_pool[0] != base) {
            same++;
        }
        if (q->q && base && ids && same == qi) {
            tic_scan_queue(qi, base, ids < NVN_REG_IDS ? ids : NVN_REG_IDS, addr);
        }
    }
}

/* --- the channel's error */

/* A page fault's info word is client << 8 | type; the names are nvgpu's, for
   the GPC clients and the MMU fault types. */
static const char *fault_unit(uint32_t info)
{
    static const char *const k_unit[] = {
        "L1 0", "texture 0", "PE 0",
        "L1 1", "texture 1", "PE 1",
        "L1 2", "texture 2", "PE 2",
        "L1 3", "texture 3", "PE 3",
        "raster", "constant cache", "GPC control",
        "PROP 0", "PROP 1", "PROP 2", "PROP 3",
    };
    const uint32_t client = info >> 8 & 0xFFu;
    return client < sizeof(k_unit) / sizeof(k_unit[0]) ? k_unit[client] : "?";
}

static const char *fault_type(uint32_t info)
{
    /* The GMMU's fault types, by number. */
    static const char *const k_type[16] = {
        "no page directory entry",
        "page directory size",
        "no page table entry",
        "past the address space",
        "unbound instance",
        "privilege",
        "read-only page",
        "write-only page",
        "pitch mask",
        "work creation",
        "bad aperture",
        "compression",
        "page kind not supported",
        "region",
        "dual page tables",
        "poisoned",
    };
    return k_type[info & 0xFu];
}

static void page_fault_log(const char *who, const NvError *e)
{
    const uint32_t info = e->info[0];
    const uint64_t addr = (uint64_t)(e->info[1] & 0xFF) << 32 | e->info[2];
    char what[1024];
    g_fault_addr_set = true;
    g_fault_addr = addr;
    Text t = text_in(what, sizeof(what));
    if (!addr_in_texture(addr, &t) && !addr_in_image_mapping(addr, &t) &&
        !addr_in_pool(addr, &t) && !addr_was_there(addr, &t)) {
        addr_nearest(addr, &t);
    }
    O2N_ERR("NVN: %s: GPU page fault (info 0x%08x: unit %s, %s), %s at 0x%lx:", who, info,
            fault_unit(info), fault_type(info), e->info[3] == 2 ? "write" : "read", UL(addr));
    /* A log line ends at O2N_LOG_LINE_MAX bytes: one line for each part. */
    for (char *part = what, *next; part && *part; part = next) {
        next = strstr(part, "; ");
        if (next) {
            *next = 0;
            next += 2;
        }
        O2N_ERR("NVN:   %s", part);
    }
    /* What happened around the page. The depth targets bound lately may be
       older than what the recorder still holds. */
    img_near_log(addr);
    space_log(addr);
    o2n_nvn_kind_log(addr);
    depth_seen_log();
    color_seen_log(addr);
}

/* Why the GPU channel of dq failed; who names the queue in the log. */
static void gpu_channel_log(const char *who, DkQueue dq)
{
    const NvGpuChannel *ch = channel_of(dq);
    if (!ch) {
        O2N_ERR("NVN: %s: deko3d says that the GPU channel is lost; the driver gives no reason",
                who);
        return;
    }
    /* The ioctls, which give the same answer each time: libnx's
       nvGpuChannelGetErrorNotification waits for the error event first, and
       deko3d's own check has cleared that. */
    NvNotification n = {0};
    NvError e = {0};
    const Result rn = nvioctlChannel_GetErrorNotification(ch->base.fd, &n);
    const Result re = nvioctlChannel_GetErrorInfo(ch->base.fd, &e);
    const u32 *const w = e.info;
    O2N_ERR("NVN: %s: its GPU channel died: error 0x%x type %u info %08x %08x %08x %08x %08x %08x "
            "%08x %08x; notification 0x%x (status 0x%x, info32 %u, info16 %u)",
            who, re, e.type, w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], rn, n.status, n.info32,
            n.info16);
    if (R_FAILED(re)) {
        return;
    }
    switch (e.type) {
    case 1:
        page_fault_log(who, &e);
        break;
    case 2:
        O2N_ERR("NVN: %s: the GPU refused a method: [%04x:%03x] = 0x%08x (irq 0x%08x)", who, w[4],
                (w[1] & 0xffff) / 4, w[3], w[0]);
        break;
    case 4:
        O2N_ERR("NVN: %s: a GPU timeout: a shader or command took too long", who);
        break;
    default: /* The line above has the type. */
        break;
    }
}

/* What a notification says when there is no error info, or none with a type:
   0 nothing, 0x100 an error it does not name. */
static int notified_error(const NvNotification *n, bool named)
{
    if (!n->status) {
        return 0;
    }
    return named && n->info32 ? (int)n->info32 : 0x100;
}

/* Asks the driver, with the ioctls described at gpu_channel_log, what went
   wrong on the channel of queue qi. The answer is 0 for nothing and -1 if it
   cannot be read. Otherwise it is an NvError type (page fault 1, method error
   2, timeout 4); when there is no error info it is the type out of the
   notification (idle timeout 8, MMU fault 31, PBDMA error 32), and 0x100 if
   that is missing too. */
static int channel_error(uint32_t qi)
{
    NvNotification n = {0};
    NvError e = {0};
    const NvGpuChannel *const ch = channel_of(g_nvn.queues[qi].q);
    if (!ch) {
        ONCE("NVN: queue %u: it is in its error state, but its GPU channel could not be found",
             qi + 1);
        return -1;
    }
    const Result told = nvioctlChannel_GetErrorNotification(ch->base.fd, &n);
    if (R_FAILED(told)) {
        ONCE("NVN: queue %u: could not read what its GPU channel says about the error (0x%x)",
             qi + 1, told);
        return -1;
    }
    const Result asked = nvioctlChannel_GetErrorInfo(ch->base.fd, &e);
    if (R_FAILED(asked)) { /* 0x275c (IoctlFailed) happens */
        ONCE("NVN: queue %u: its GPU channel gives no details (0x%x); from the notification: "
             "status 0x%x, info32 %u, info16 %u",
             qi + 1, asked, n.status, n.info32, n.info16);
        return notified_error(&n, true);
    }
    return e.type ? (int)e.type : notified_error(&n, false);
}

/* --- how far the GPU got */

/* Counted back from seq (1: the list before it): the newest list from `from`
   to `to` back that the GPU passed; 0: none. A list with no report counts as
   not passed. */
static uint32_t back_to_passed(const QueueRing *r, uint32_t seq, uint32_t from, uint32_t to)
{
    for (uint32_t back = from; back <= to && back <= seq; back++) {
        if (list_passed(r, seq - back) == 1) {
            return back;
        }
    }
    return 0;
}

/* The newest list before seq that the GPU passed; ~0: none known. */
static uint32_t newest_passed(const QueueRing *r, uint32_t seq)
{
    const uint32_t back = back_to_passed(r, seq, 1, PROG_N);
    return back ? seq - back : ~0u;
}

/* The queue's last 16 lists, the newest first: their records, and the GPU's
   report on each with its raw timestamp. */
static void list_table_log(uint32_t qi, const QueueRing *r, bool in_submit)
{
    for (uint32_t back = 1; back <= 16 && back <= r->seq; back++) {
        const uint32_t s = r->seq - back, i = s % PROG_N;
        const uint64_t first = s ? r->list_rec[(s - 1) % PROG_N] + 1 : 1;
        const int passed = list_passed(r, s);
        O2N_ERR("NVN: queue %u: in list %u are the records %lu-%lu: %s (its report slot %s, "
                "timestamp 0x%lx)%s",
                qi + 1, s, UL(first), UL(r->list_rec[i]),
                passed == 1 ? "the GPU passed it" : passed == 0 ? "not passed" : "not known",
                r->prog_ok[i] ? "armed" : "not armed", UL(r->prog_cpu ? r->prog_cpu[i].ts : 0),
                in_submit && back == 1 ? " (not sent yet)" : "");
    }
}

/* --- the run watchdog's questions (boot.c). It asks from its own thread and
   reads the rings without a lock: in a hang the service thread stands at a
   fence and sends nothing, so no submit would see the error. */

/* For the watchdog, which calls it twice a second. Counts, for the worst
   queue, how many calls in a row found the newest list sent but not finished
   and no other list finished either. It counts calls because the clock also
   runs while the console sleeps or shows the HOME menu, and that is no
   stall. */
uint32_t o2n_nvn_gpu_stall_ticks(void)
{
    static struct {
        uint32_t passed, ticks;
    } seen[NVN_MAX_QUEUES];
    uint32_t most = 0;
    for (uint32_t qi = 0; qi < NVN_MAX_QUEUES; qi++) {
        const QueueRing *const r = &g_rings[qi];
        const uint32_t seq = __atomic_load_n(&r->seq, __ATOMIC_ACQUIRE);
        const uint32_t passed = newest_passed(r, seq);
        /* A newest list without a report slot is not known to be waited for. */
        const bool waits = seq && list_passed(r, seq - 1) == 0;
        if (waits && passed == seen[qi].passed) {
            seen[qi].ticks++;
        } else {
            seen[qi].passed = passed;
            seen[qi].ticks = 0;
        }
        most = seen[qi].ticks > most ? seen[qi].ticks : most;
    }
    return most;
}

/* For the heartbeat line: with gpu_marks the last mark the GPU passed and the
   work after it, then each queue's newest passed list and its lists sent. */
void o2n_nvn_gpu_brief(char *out, size_t n)
{
    Text t = text_in(out, n);
    uint32_t s;
    if (mk_passed(&s)) {
        const struct MkSlot *m = &g_mk.w[s % MK_N];
        text_add(&t, "mark %u of %u passed (", s, g_mk.next);
        if (m->at) {
            text_add(&t, "present step %u); ", m->at);
        } else {
            text_add(&t, "queue %u: %s %016lx %016lx", m->q + 1u, m->a ? "draw" : "dispatch",
                     UL(m->a), UL(m->b));
            if (m->g) {
                text_add(&t, ", geometry %016lx", UL(m->g));
            }
            text_add(&t, ", %u x %u", m->count, m->inst);
            const uint32_t *w = m->ind ? (const uint32_t *)gpu_cpu_any(m->ind, 16) : NULL;
            if (w) {
                text_add(&t, ", indirect %08x %08x %08x %08x", w[0], w[1], w[2], w[3]);
            } else if (m->ind) {
                text_add(&t, ", indirect not readable");
            }
            text_add(&t, "); ");
        }
    }
    for (uint32_t qi = 0; qi < NVN_MAX_QUEUES; qi++) {
        const uint32_t seq = __atomic_load_n(&g_rings[qi].seq, __ATOMIC_ACQUIRE);
        if (seq) {
            text_add(&t, "q%u %d/%u ", qi + 1, (int)newest_passed(&g_rings[qi], seq), seq);
        }
    }
}

/* channel_error of a queue that has sent work; -1 for any other. */
static int sent_error(uint32_t qi)
{
    return g_rings[qi].seq ? channel_error(qi) : -1;
}

/* For the heartbeat too: each queue's channel error ("q1 none q2 error 1": a
   page fault on queue 2's channel). */
void o2n_nvn_channel_brief(char *out, size_t n)
{
    Text t = text_in(out, n);
    for (uint32_t qi = 0; qi < NVN_MAX_QUEUES; qi++) {
        const int e = sent_error(qi);
        if (e > 0) {
            text_add(&t, "q%u error %d ", qi + 1, e);
        } else if (e == 0) {
            text_add(&t, "q%u none ", qi + 1);
        }
    }
}

static void event_seen_log(uint32_t qi, bool signal)
{
    const EvSeen *v = &g_ev_seen[qi][signal];
    if (!v->gpu) {
        return;
    }
    const uint8_t *word = gpu_cpu_any(v->gpu, 4);
    uint32_t now = 0;
    if (word) {
        armDCacheFlush((void *)(uintptr_t)word, 4);
        memcpy(&now, word, 4);
    }
    const char *how = signal ? (v->mode ? "add" : "write") : (v->mode ? "at least" : "exactly");
    O2N_ERR("NVN: watchdog: queue %u: the newest %s in what it ran (record %lu): %s %u at GPU "
            "0x%lx; found there: %u%s",
            qi + 1, signal ? "signal" : "wait", UL(v->rec), how, v->value, UL(v->gpu), now,
            word ? "" : " (no CPU address)");
}

/* The newest record of that kind on queue qi, from record `from` back, that
   the flight recorder still has; 0: none. */
static uint64_t fr_find_back(uint32_t qi, uint64_t from, uint32_t kind)
{
    const uint64_t oldest = from >= FR_N - 1 ? from - (FR_N - 2) : 1;
    for (uint64_t rec = from; rec >= oldest; rec--) {
        uint8_t start[16];
        uint32_t op = 0, size, kept;
        if (fr_get(qi, rec, &op, &size, start, sizeof(start), &kept) && op == kind) {
            return rec;
        }
    }
    return 0;
}

/* The records around the work the GPU stopped at by its marks, and the last
   render-target bind before it. */
static void mark_records_dump(const struct MkSlot *m)
{
    const uint64_t rec = m->rec, around = 24;
    fr_dump_range(m->q, rec > around ? rec - around : 1, rec + around,
                  "near what follows the last mark that the GPU came by", 2 * around + 1, false);
    const uint64_t bind = m->q < FR_QUEUES ? fr_find_back(m->q, rec, OP_RENDER_TARGETS) : 0;
    if (bind) {
        fr_dump_range(m->q, bind, bind, "the last render-target bind before it", 1, false);
    }
}

/* What the driver says of queue qi's channel. */
static void hang_channel(uint32_t qi)
{
    char name[24];
    const int e = sent_error(qi);
    if (e > 0) {
        o2n_snprintf(name, sizeof(name), "watchdog: queue %u", qi + 1);
        gpu_channel_log(name, g_nvn.queues[qi].q);
    } else if (e == 0) {
        O2N_ERR("NVN: watchdog: queue %u: no error on its GPU channel, so the GPU still works "
                "on it or waits",
                qi + 1);
    }
}

static void hang_lists(uint32_t qi)
{
    const QueueRing *const r = &g_rings[qi];
    if (r->seq) {
        O2N_ERR("NVN: watchdog: queue %u has sent %u lists; the newest 16:", qi + 1, r->seq);
        list_table_log(qi, r, false);
    }
}

/* A queue's oldest list not passed is where it stopped, known without
   gpu_marks too. All its records (not only FR_DUMP_MAX): room is made in the
   log ring first. */
static void hang_records(uint32_t qi)
{
    const QueueRing *const r = &g_rings[qi];
    const uint32_t passed = newest_passed(r, r->seq);
    if (qi >= FR_QUEUES || passed == ~0u || passed + 1 >= r->seq || list_passed(r, passed + 1)) {
        return;
    }
    const uint64_t done = r->list_rec[passed % PROG_N];
    o2n_logfile_pump();
    fr_dump_range(qi, done + 1, r->list_rec[(passed + 1) % PROG_N],
                  "the first list that the GPU did not finish", 4096u, false);
}

static void hang_events(uint32_t qi)
{
    event_seen_log(qi, false);
    event_seen_log(qi, true);
}

/* The GPU hangs: all that is known of where, each part for all queues. */
void o2n_nvn_hang_report(void)
{
    static void (*const k_parts[])(uint32_t qi) = {hang_channel, hang_lists, hang_records,
                                                   hang_events};
    for (uint32_t i = 0; i < sizeof(k_parts) / sizeof(k_parts[0]); i++) {
        for (uint32_t qi = 0; qi < NVN_MAX_QUEUES; qi++) {
            k_parts[i](qi);
        }
    }
    mk_report();
    uint32_t s;
    const struct MkSlot *const m = mk_passed(&s) ? &g_mk.w[s % MK_N] : NULL;
    if (m && !m->at) {
        mark_records_dump(m);
    }
}

/* --- the service thread's reports */

/* o2n_nvn_fault_report_wait waits while one is written. */
static void fault_reporting(bool on)
{
    __atomic_store_n(&g_fault_reporting, on, __ATOMIC_RELEASE);
}

static void fault_report_end(void)
{
    mk_report();
    if (g_fault_addr_set) {
        tic_scan_log(g_fault_addr);
    }
    fault_reporting(false);
}

static void queue_channel_log(uint32_t qi)
{
    char who[16];
    snprintf(who, sizeof(who), "queue %u", qi + 1);
    gpu_channel_log(who, g_nvn.queues[qi].q);
}

/* The one report of queue qi, which deko3d holds for failed. */
static void queue_fault_log(uint32_t qi, const struct QueueFault *f)
{
    const uint64_t last = g_nvn.queues[qi].records;
    fault_reporting(true);
    queue_channel_log(qi);
    O2N_ERR("NVN: queue %u: replay came as far as record %lu (op %u); at submit %lu its "
            "channel was found dead (records %lu-%lu had gone out just before)",
            qi + 1, UL(g_rec_index), g_rec_op, UL(f->submit), UL(f->recs[0]), UL(f->recs[1]));
    if (g_cap_on) {
        cap_stop("the GPU channel failed");
    }
    if (!f->submit) { /* fault_seen has not dumped them */
        fr_dump(qi, last > 400 ? last - 400 : 1, last,
                "what was replayed last when the GPU channel was found dead");
    }
    fault_report_end();
}

/* After a deko3d call failed: each queue deko3d holds for failed, once. */
static void gpu_error_report(void)
{
    for (uint32_t qi = 0; qi < NVN_MAX_QUEUES; qi++) {
        const DkQueue dq = g_nvn.queues[qi].q;
        if (dq && !g_fault[qi].logged && dkQueueIsInErrorState(dq)) {
            g_fault[qi].logged = true;
            queue_fault_log(qi, &g_fault[qi]);
        }
    }
}

/* The error event is set at a submit for the first time. Only what was sent
   can have failed, so the records of the submits before this one, and of
   those the ones after the newest list the GPU reported done. */
static void fault_seen(uint32_t qi, const NvnQueueHost *q, struct QueueFault *f)
{
    fault_reporting(true);
    f->submit = q->submits + 1;
    f->recs[0] = f->last[0];
    f->recs[1] = f->last[1];
    O2N_ERR("NVN: queue %u: an error of its GPU channel came to light as submit %lu was to be made "
            "(records %lu-%lu went with the submit before)",
            qi + 1, UL(f->submit), UL(f->recs[0]), UL(f->recs[1]));
    if (g_cap_on) {
        cap_stop("there is an error on the GPU channel");
    }
    queue_channel_log(qi);
    const QueueRing *r = &g_rings[qi];
    const uint64_t sent = f->last[1];
    /* From 2 back: the newest list is this submit's own, not sent yet. */
    const uint32_t back = back_to_passed(r, r->seq, 2, PROG_N), list = r->seq - back;
    const uint64_t done = back ? r->list_rec[list % PROG_N] : 0;
    if (back && done < sent) {
        const uint64_t end = sent - done > FR_FAULT_MAX ? done + FR_FAULT_MAX : sent;
        O2N_ERR("NVN: queue %u: list %u, up to record %lu, is the last the GPU reported as done, "
                "%u lists back; so records %lu-%lu contain what failed%s",
                qi + 1, list, UL(done), back - 1, UL(done + 1), UL(sent),
                end < sent ? " (the first part dumped)" : "");
        O2N_ERR("NVN: queue %u: up to the fault, no submit found the GPU further back than %u "
                "lists (that was submit %lu)",
                qi + 1, f->behind, UL(f->behind_at));
        list_table_log(qi, r, true);
        wlog_dump(qi, done + 1, g_fault_addr);
        fr_dump_range(qi, done + 1, end, "records of the lists the GPU did not report as done; "
                                         "what failed is one of these", FR_FAULT_MAX, true);
    } else {
        if (back) {
            O2N_ERR("NVN: queue %u: all lists sent were reported as done, up to list %u and its "
                    "last record %lu; what failed came later",
                    qi + 1, list, UL(done));
            fr_dump_writes(qi, sent, "what had been submitted last when the GPU channel reported "
                                     "its error");
        } else {
            fr_dump_writes(qi, sent, "the last records submitted before the GPU channel signalled "
                           "its error (no progress report tells which): the GPU is behind, so the "
                           "one that failed is one of them");
        }
        list_table_log(qi, r, true);
        wlog_dump(qi, sent > 4000 ? sent - 4000 : 1, g_fault_addr);
    }
    fault_report_end();
}

/* Before each submit: looks at the channel's error event and leaves it set
   (deko3d reads it only when a kickoff fails), as the first submit that finds
   it says best which work failed. Until then, how far the GPU runs behind. */
static void gpu_error_poll(NvnQueueHost *q, uint64_t rec_lo)
{
    enum { LAG_MOST = 32 };
    const uint32_t qi = (uint32_t)(q - g_nvn.queues);
    struct QueueFault *f = &g_fault[qi];
    if (!f->submit) {
        if (gpu_channel_signalled(q->q)) {
            fault_seen(qi, q, f);
        } else {
            const QueueRing *r = &g_rings[qi];
            const uint32_t back = back_to_passed(r, r->seq, 2, LAG_MOST + 1);
            const uint32_t sent = r->seq ? r->seq - 1 : 0;
            const uint32_t behind = back ? back - 2 : sent < LAG_MOST ? sent : LAG_MOST;
            if (behind > f->behind) {
                f->behind = behind;
                f->behind_at = q->submits;
            }
        }
    }
    f->last[0] = rec_lo;
    f->last[1] = q->records;
}

/* Any thread, before the process ends: gives a report being written up to ms
   to finish. */
void o2n_nvn_fault_report_wait(uint32_t ms)
{
    while (ms && __atomic_load_n(&g_fault_reporting, __ATOMIC_ACQUIRE)) {
        svcSleepThread(10000000ull);
        ms -= ms < 10 ? ms : 10;
    }
}

/* A CPU fault in a service call, back at the guard: the call is over. */
static void service_guard_hit(NvnCall *c)
{
    guard_log(c->op < NC_OPS && k_nc_names[c->op] ? k_nc_names[c->op] : "service call");
    if (c->op == NC_SUBMIT) {
        /* The jump went past replay_list's end: without this every later list
           would be refused as one replayed inside another. */
        g_replaying = false;
        const uint32_t slot = (uint32_t)c->a[0];
        DkQueue dq = slot && slot <= NVN_MAX_QUEUES ? g_nvn.queues[slot - 1].q : NULL;
        const char *const chan = !dq                         ? "is gone"
                                 : dkQueueIsInErrorState(dq) ? "has failed"
                                                             : "is fine";
        O2N_ERR("NVN: ... in queue %u at record %lu (record op %u): the submit ends there, and "
                "what follows is dropped; the GPU channel %s",
                slot, UL(g_rec_index), g_rec_op, chan);
    }
    c->result = k_fail;
    gpu_error_report();
}

/* Every service call comes through here, on the service thread. */
uint32_t o2n_nvn_service(void *arg)
{
    NvnCall *c = arg;
    const uint32_t op = c->op;
    if (op < NC_OPS) {
        g_nc_calls[op]++;
    }
    NvnGuard g;
    if (GUARD_TRY(&g)) {
        service_guard_hit(c);
        return 0;
    }
    const uint64_t start = armGetSystemTick();
    service_call(c);
    if (op < NC_OPS) {
        g_nc_ns[op] += armTicksToNs(armGetSystemTick() - start);
    }
    GUARD_END(&g);
    return 0;
}

/* --- queued queue work (nvn_priv.h NvnPost) --------------------------------------------
 *
 * The queue's head and the entries up to it belong to the game threads that
 * queue; the service thread reads them after an acquire of the head, runs
 * them in order and gives them back with a release of the tail. A request
 * (o2n_gfx_run, o2n_gfx_peek) is a call a game thread stands waiting for: it
 * comes after the work queued before it, unless that work cannot matter to
 * it. All of this runs on the service thread. */

/* The request seen last: its number, the queue's head at that moment (its
   turn comes when the tail gets there) and the time. */
static struct {
    uint32_t seq, head;
    uint64_t tick;
    bool valid;
    bool counted;  /* in g_post_waited */
    bool deferred; /* a sync wait that let later work go first (sync_wait_defer) */
} g_req;

static void req_note(uint32_t seq)
{
    if (g_req.valid && g_req.seq == seq) {
        return;
    }
    g_req.valid = true;
    g_req.seq = seq;
    g_req.counted = g_req.deferred = false;
    g_req.head = __atomic_load_n(&g_nvn_post.head, __ATOMIC_ACQUIRE);
    g_req.tick = armGetSystemTick();
}

/* How long the request has been known here. */
static uint64_t req_age_ns(void)
{
    return armTicksToNs(armGetSystemTick() - g_req.tick);
}

/* The call a peeked request carries, NULL when it is for other code. */
static NvnCall *req_call(uint32_t op, const uint64_t a[2])
{
    const bool ours =
        op == O2N_GFX_OP_RUN && a[0] == (uint64_t)(uintptr_t)o2n_nvn_service;
    return ours ? (NvnCall *)(uintptr_t)a[1] : NULL;
}

/* For a sync wait that could be answered early: its sync, provided the newest
   fence for it was run, or NULL. `posted` counts queued fences only; one that
   sits in a command buffer comes with a submit and is not in it. */
static NvnSyncHost *sync_answerable(const NvnCall *c)
{
    const uint32_t i = (uint32_t)c->a[0] - 1;
    if (c->op != NC_SYNC_POLL || i >= NVN_MAX_SYNCS) {
        return NULL;
    }
    NvnSyncHost *s = &g_nvn.syncs[i];
    return sync_fence_queued(s) || __atomic_load_n(&s->cmd_fenced, __ATOMIC_ACQUIRE) ? NULL : s;
}

/* A timed sync wait whose turn has come while the GPU has not passed the
   fence, with more work queued: that work runs now. Standing in the wait (up
   to NVN_WAIT_SLICE_NS) would keep it from the GPU. The wait gets its answer
   between records (o2n_nvn_serve_early) once the fence has passed or its time
   is up, or in its turn when the queue is empty. gpu_serialize wants every
   call in its turn. */
static bool sync_wait_defer(const NvnCall *c)
{
    if (!c->a[1] || g_serialize ||
        g_nvn_post.tail == __atomic_load_n(&g_nvn_post.head, __ATOMIC_ACQUIRE)) {
        return false;
    }
    NvnSyncHost *s = sync_answerable(c);
    return s && __atomic_load_n(&s->state, __ATOMIC_ACQUIRE) == 1 &&
           dkFenceWait(&s->fence, 0) != DkResult_Success && req_age_ns() < c->a[1];
}

/* Whether the waiting request is to be served now: once the work queued
   before it is done, if it is no sync wait that lets later work go first. */
bool o2n_nvn_request_ready(void)
{
    uint32_t seq;
    uint64_t a[2];
    const uint32_t op = o2n_gfx_peek(a, &seq);
    if (op == O2N_GFX_OP_NONE) {
        return false;
    }
    req_note(seq);
    const bool in_turn = (int32_t)(g_nvn_post.tail - g_req.head) >= 0;
    const NvnCall *const c = in_turn ? req_call(op, a) : NULL;
    const bool defer = c && sync_wait_defer(c);
    if (defer && !g_req.deferred) {
        g_post_deferred++;
        g_req.deferred = true;
        g_req.counted = true; /* the GPU keeps it waiting, not queued work */
    }
    return in_turn && !defer;
}

/* Counts a request that has to wait for queued work, once. */
static void post_note_waiting(void)
{
    uint64_t a[2];
    uint32_t seq;
    const uint32_t op = o2n_gfx_peek(a, &seq);
    if (op == O2N_GFX_OP_NONE) {
        return;
    }
    req_note(seq);
    if (!g_req.counted) {
        const NvnCall *c = req_call(op, a);
        g_req.counted = true;
        g_post_waited[c && c->op < NC_OPS ? c->op : 0]++;
    }
}

/* Runs queued call c; false: it is a present that was set aside instead. With
   gpu_present_wait = game that is so with no image free, or others set aside
   before it. */
static bool post_run(NvnCall *c)
{
    if (c->op == NC_PRESENT && g_nvn_present_game && (pp_any() || !o2n_gfx_image_wait(0)) &&
        pp_add(c)) {
        return false;
    }
    o2n_nvn_service(c);
    return true;
}

/* A fence of sync number `sync` was run: a game thread may wait for that
   (nvn.c sync_wait_here). */
static void sync_fence_done(uint32_t sync)
{
    if (sync - 1 < NVN_MAX_SYNCS) {
        uint32_t *const done = &g_nvn.syncs[sync - 1].done;
        __atomic_add_fetch(done, 1, __ATOMIC_RELEASE);
        svcSignalToAddress(done, SignalType_Signal, 0, -1);
    }
}

/* Runs one piece of queued work: a present that was set aside and has its
   image, or the oldest call. False: there is none. */
bool o2n_nvn_post_step(void)
{
    if (pp_ready()) {
        pp_run();
        return true;
    }
    NvnPost *const post = &g_nvn_post;
    const uint32_t n = post->tail;
    if (__atomic_load_n(&post->head, __ATOMIC_ACQUIRE) == n) {
        return false;
    }
    post_note_waiting();
    NvnPostEntry *const e = &post->e[n % NVN_POST_SLOTS];
    NvnCall c = e->c;
    if (e->need && pp_any()) {
        /* Queued by a thread that has a window texture again before the
           present that frees it ran: that present comes first. */
        pp_flush(e->need);
    }
    if (c.op == NC_SUBMIT) {
        c.p[0] = e->handles; /* in post->ctl, the game's until ctl_tail passes them */
    }
    const bool ran = post_run(&c);
    if (c.op == NC_QUEUE_FENCE) {
        sync_fence_done((uint32_t)c.a[1]);
    }
    /* The entry and its part of ctl have been read. */
    __atomic_store_n(&post->ctl_tail, e->ctl_end, __ATOMIC_RELEASE);
    __atomic_store_n(&post->tail, n + 1, __ATOMIC_RELEASE);
    if (ran && c.op == NC_PRESENT) {
        presents_run_add();
    }
    return true;
}

/* Could the texture that call c sets up change page kinds under draws that
   are still to come? It could if it is a depth or stencil texture, since
   those set the kind of whole pages (rekind in nvn_vpool.c for virtual pools,
   the mapping deko3d makes for others), and the game had another kind of
   depth target there, now finalized, with draws not sent so far. It does not
   if the pages of a virtual pool are of that kind anyway
   (o2n_nvn_vtex_kind_kept), as with a game that recreates its depth targets
   in the same place each frame. The layout is worked out as in tex_init. */
static bool tex_init_rekinds(const NvnCall *c)
{
    const NvnTex *const t = c->p[0];
    const O2nNvnFormat *const f = t ? o2n_nvn_format(t->format) : NULL;
    if (!f) {
        return true; /* not known: careful */
    }
    if (!(f->flags & O2N_FMT_DEPTH)) {
        return false;
    }
    const uint32_t pool = t->pool && t->pool->magic == NVN_POOL_MAGIC ? t->pool->slot : 0;
    DkImageLayout l;
    if (pool - 1 >= NVN_MAX_POOLS || !g_nvn.pools[pool - 1].virt.pool || t->off < 0 ||
        !o2n_nvn_layout(t, &l)) {
        return true;
    }
    uint64_t off = (uint64_t)t->off;
    if (t->cut) {
        /* Without its largest levels: the image starts further in. */
        const uint64_t whole = dkImageLayoutGetSize(&l);
        if (!o2n_nvn_layout_cut(t, &l) || dkImageLayoutGetSize(&l) >= whole) {
            return true;
        }
        off += whole - dkImageLayoutGetSize(&l);
    }
    return !o2n_nvn_vtex_kind_kept(&l, pool, off);
}

/* The same for request seq, looked at every 32 records of a replay: a yes is
   remembered. It stays one while the request waits, since only set-ups and
   MapVirtual change page kinds and no such call is answered before it. */
static bool tex_init_waits(const NvnCall *c, uint32_t seq)
{
    static struct {
        uint32_t seq;
        bool valid;
    } waits;
    if (!waits.valid || waits.seq != seq) {
        if (!tex_init_rekinds(c)) {
            return false;
        }
        waits.valid = true;
        waits.seq = seq;
    }
    return true;
}

/* The early answer to a sync wait; false: not yet. */
static bool sync_early(NvnCall *c, uint32_t seq)
{
    const uint32_t r = sync_poll((uint32_t)c->a[0], 0, c->a[2] != 0);
    if (r == NVN_SYNC_TIMEOUT_EXPIRED && c->a[1]) {
        /* A timed wait goes on, unless it is the one that let later work run
           (sync_wait_defer) and its time is up. */
        const bool let_pass = g_req.valid && g_req.deferred && g_req.seq == seq;
        if (!let_pass || req_age_ns() < c->a[1]) {
            return false;
        }
    }
    if (r == NVN_SYNC_ALREADY_SIGNALED) {
        ts_poll(); /* the reports before it are done, as for NC_SYNC_POLL */
    }
    g_nc_calls[NC_SYNC_POLL]++;
    g_post_early++;
    c->result = r;
    o2n_gfx_serve_done(0);
    return true;
}

/* Lets a waiting request pass the queued work in front of it, where that work
   has no say in the answer. This is tried between records only: after each
   queued call, every 32 records of a long replay, at early lists (list_split)
   and during a present's wait for an image.
   - NC_RANGE and NC_TEX_INIT ask for the address of a pool range or for a
     texture. The block, slot or image made for them cannot appear in commands
     recorded earlier, and as a finalize that is still queued has not freed
     its slot, no slot is reused under a queued draw. Without this a game
     that sends many submits a frame waits long for such calls. Exceptions:
     gpu_serialize, and depth set-ups that change page kinds.
   - NC_SYNC_POLL can be answered as soon as the fences of its sync were run,
     if the answer takes no waiting: the sync has passed, or the caller gave
     no time to wait. */
bool o2n_nvn_serve_early(void)
{
    uint64_t a[2];
    uint32_t seq;
    o2n_nvn_ts_serve();
    NvnCall *const c = req_call(o2n_gfx_peek(a, &seq), a);
    const uint32_t op = c ? c->op : 0;
    switch (op) {
    case NC_SYNC_POLL:
        return sync_answerable(c) && sync_early(c, seq);
    case NC_TEX_INIT:
    case NC_RANGE:
        if (g_serialize || (op == NC_TEX_INIT && tex_init_waits(c, seq))) {
            return false; /* in its turn */
        }
        (void)o2n_nvn_service(c);
        g_post_early_made++;
        o2n_gfx_serve_done(0);
        return true;
    default:
        return false;
    }
}

/* A queue of the runtime's own for copies and fences: no scratch or zcull
   memory, and a high priority, so that the GPU turns to it soon while the
   game's queues are busy. what: for queue_try. */
static DkQueue copy_queue_make(const char *what)
{
    DkQueueMaker maker;
    dkQueueMakerDefaults(&maker, g_nvn.dev);
    maker.perWarpScratchMemorySize = 0;
    maker.flags = DkQueueFlags_DisableZcull | DkQueueFlags_HighPrio;
    return queue_try(&maker, what);
}

/* nvnTextureWriteTexels and ReadTexels on block-linear textures the CPU does
   not do itself (nvn.c bl_cpu_read). The texels, packed rows as the calls
   have them, pass through a staging block and a GPU copy that is waited for,
   since the calls are synchronous. A write is ordered after the earlier
   submits of the first live queue. A read has a queue of its own: in NVN it
   is a CPU read of memory the game has waited for, ordered after nothing it
   queued since, and behind the first live queue's work it could take a frame
   and more on a GPU-bound game. */
#define TEXEL_STAGING_MAX (32u << 20)
#define TEXEL_STAGING_STEP (1u << 20)
#define TEXEL_CMDMEM 0x4000u /* the commands of one copy */
static struct {
    DkMemBlock staging;
    uint64_t staging_size;
    DkQueue q;
    DkCmdBuf cb;
    DkMemBlock cmd;
    bool tried, bad; /* the read queue: one try, one fault */
} g_texel;

/* Whether reads can use their own queue, made for the first one. */
static bool texel_queue(void)
{
    if (g_texel.tried) {
        return g_texel.q && !g_texel.bad;
    }
    g_texel.tried = true;
    DkMemBlockMaker mm;
    dkMemBlockMakerDefaults(&mm, g_nvn.dev, TEXEL_CMDMEM);
    g_texel.cmd = memblock_create(&mm);
    if (g_texel.cmd) {
        DkCmdBufMaker cm;
        dkCmdBufMakerDefaults(&cm, g_nvn.dev);
        g_texel.cb = dkCmdBufCreate(&cm);
    }
    if (g_texel.cb) {
        dkCmdBufAddMemory(g_texel.cb, g_texel.cmd, 0, TEXEL_CMDMEM);
        g_texel.q = copy_queue_make("dkQueueCreate (texel read queue)");
    }
    if (g_texel.q) {
        O2N_INFO("NVN: texel reads from block-linear textures have a queue of their own, for "
                 "copies, with high priority: they no longer wait for the game's work");
    } else {
        O2N_ERR("NVN: no queue of its own for texel reads: those of block-linear textures come "
                "after all work on the game's first queue");
    }
    return g_texel.q != NULL;
}

/* Device reset: the next device may try for a read queue again. */
static void texel_fini(void)
{
    queue_drop(&g_texel.q, &g_texel.cb);
    block_free(&g_texel.cmd);
    block_free(&g_texel.staging);
    g_texel.staging_size = 0;
    g_texel.tried = g_texel.bad = false;
}

/* --- the stall probe ---------------------------------------------------------
 *
 * With diagnostics: a queue made with the device that nothing uses, so that
 * the run watchdog can find out what a stalled GPU still does. Its report
 * reads each list's progress slot, which is in memory the GPU caches: until a
 * later flush on the GPU a finished list can read "not passed", so the report
 * cannot tell a GPU that stopped inside a list from one that never began it
 * or runs nothing at all. */
static bool g_stall_probed;
static DkQueue g_stall_q;

static void stall_queue_make(void)
{
    if (!g_o2n_gfx.diagnostics || g_stall_q) {
        return;
    }
    g_stall_q = copy_queue_make("dkQueueCreate (stall probe queue)");
    if (g_stall_q) {
        return;
    }
    O2N_ERR("NVN: there is no stall probe queue: a report of a GPU stall cannot say whether the "
            "GPU still runs other queues");
}

/* Device reset. */
static void stall_queue_fini(void)
{
    const DkQueue old = g_stall_q;
    g_stall_q = NULL;
    g_stall_probed = false; /* once more on the next device */
    if (old) {
        dkQueueDestroy(old);
    }
}

/* What the GPU driver says of the queue's last submission. */
static void stall_driver_log(uint32_t qi)
{
    const DkQueue dq = g_nvn.queues[qi].q;
    if (!dq) {
        return;
    }
    const NvGpuChannel *ch = (NvGpuChannel *)((uint8_t *)dq + DK_QUEUE_CHANNEL_OFFSET);
    if (!ch->base.has_init || !ch->base.fd) {
        return;
    }
    NvFence f = ch->fence;
    const Result rc = nvFenceWait(&f, 0);
    const char *state = "not known";
    if (R_SUCCEEDED(rc)) {
        state = "done";
    } else if (rc == MAKERESULT(Module_LibnxNvidia, LibnxNvidiaError_Timeout)) {
        state = "not done";
    }
    O2N_ERR("NVN: stall probe: queue %u: the driver was asked about its newest work (syncpoint %u "
            "at %u): %s (0x%x)",
            qi + 1, f.id, f.value, state, rc);
}

/* A fence with a cache flush on the probe queue, which tells whether the GPU
   does any work. */
static void stall_flush(void)
{
    DkFence done;
    O2N_ERR("NVN: stall probe: a fence with a cache flush goes out on a queue of the runtime's own "
            "(without a line on how it ended, the driver or deko3d did not take it)");
    o2n_logfile_pump();
    const uint64_t sent = armGetSystemTick();
    dkQueueSignalFence(g_stall_q, &done, true);
    dkQueueFlush(g_stall_q);
    const DkResult answer = dkFenceWait(&done, 2000000000ll);
    const unsigned long us = (unsigned long)(armTicksToNs(armGetSystemTick() - sent) / 1000);
    if (answer == DkResult_Success) {
        O2N_ERR("NVN: stall probe: other queues still run, as the GPU did a fence with a cache "
                "flush on the runtime's own in %lu us: the stalled queue waits for something, or "
                "its work can be put aside",
                us);
        return;
    }
    O2N_ERR("NVN: stall probe: a fence on a queue the game does not use had no answer after "
            "%lu us (result %d), so the GPU does no work at all: that of the stalled queue "
            "occupies it",
            us, (int)answer);
}

/* The stall probe. The first time a device is reported stalled, the run
   watchdog starts a thread for this. It logs what the driver knows about each
   queue, then flushes the cache with a fence on the probe queue and compares
   the progress slots from before with those from after. fp_stall_where is
   asked both times, since the frame timestamps can need the flush as well to
   be seen. The error guard protects the service thread only, so a deko3d
   error here is the end of this thread, but of no other. */
void o2n_nvn_stall_probe(void)
{
    if (g_stall_probed) {
        return;
    }
    g_stall_tls = armGetTls(); /* before deko3d is asked anything */
    g_stall_probed = true;
    fp_stall_where();
    uint32_t passed[NVN_MAX_QUEUES]; /* the newest list, before the flush */
    for (uint32_t qi = 0; qi < NVN_MAX_QUEUES; qi++) {
        const QueueRing *const r = &g_rings[qi];
        const uint32_t made = __atomic_load_n(&r->seq, __ATOMIC_ACQUIRE);
        passed[qi] = newest_passed(r, made);
        if (made) {
            stall_driver_log(qi);
        }
    }
    if (!g_stall_q) {
        O2N_ERR("NVN: stall probe: there is no queue to probe with, as diagnostics were off");
        return;
    }
    stall_flush();
    for (uint32_t qi = 0; qi < NVN_MAX_QUEUES; qi++) {
        const QueueRing *const r = &g_rings[qi];
        const uint32_t made = __atomic_load_n(&r->seq, __ATOMIC_ACQUIRE);
        if (!made) {
            continue;
        }
        /* ~0, none passed, prints as -1. */
        const int before = (int)passed[qi], now = (int)newest_passed(r, made);
        O2N_ERR("NVN: stall probe: queue %u: of its lists the GPU had passed number %d when "
                "the flush began and %d when it was over; %u were made, and the last may never "
                "have been sent",
                qi + 1, before, now, made);
    }
    fp_stall_where();
}

/* The lowest queue the game has, NULL for none. */
static NvnQueueHost *first_queue(void)
{
    for (uint32_t i = 0; i < NVN_MAX_QUEUES; i++) {
        if (g_nvn.queues[i].q) {
            return &g_nvn.queues[i];
        }
    }
    return NULL;
}

/* The staging block, made larger when bytes do not fit it. */
static bool texel_staging(uint64_t bytes, bool read)
{
    if (bytes <= g_texel.staging_size) {
        return true;
    }
    block_free(&g_texel.staging);
    g_texel.staging_size = 0;
    const uint64_t size =
        (bytes + TEXEL_STAGING_STEP - 1) & ~(uint64_t)(TEXEL_STAGING_STEP - 1);
    DkMemBlockMaker mm;
    dkMemBlockMakerDefaults(&mm, g_nvn.dev, (uint32_t)size);
    /* Uncached on both sides, so no line of it goes stale in the L2. */
    mm.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuUncached;
    g_texel.staging = memblock_create(&mm);
    if (!g_texel.staging) {
        ONCE("NVN: %lu MiB for the staging of texels were not to be had",
             (unsigned long)(size >> 20));
        return false;
    }
    g_texel.staging_size = size;
    O2N_INFO("NVN: %lu MiB for the staging of texels, made at the first %s of a block-linear "
             "texture",
             (unsigned long)(size >> 20), read ? "read" : "write");
    return true;
}

/* The commands for a copy of texels go on the game's first queue: behind all
   it has drawn, and waited for. */
static void texel_copy_game(NvnQueueHost *q, bool read, const DkCopyBuf *buf,
                            const DkImageView *v, const DkImageRect *at)
{
    ring_begin(q);
    dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
    if (read) {
        dkCmdBufCopyImageToBuffer(q->cb, v, at, buf, 0);
    } else {
        dkCmdBufCopyBufferToImage(q->cb, buf, v, at, 0);
        /* What samples it later must not find old texture cache lines. */
        dkCmdBufBarrier(q->cb, DkBarrier_Full, DkInvalidateFlags_Image);
    }
    ring_submit(q);
    dkQueueWaitIdle(q->q);
}

/* A read on the queue for reads, whose command memory starts over each time.
   False: the GPU lost that queue. */
static bool texel_copy_own(uint32_t slot, const DkCopyBuf *buf, const DkImageView *v,
                           const DkImageRect *at)
{
    dkCmdBufClear(g_texel.cb);
    dkCmdBufCopyImageToBuffer(g_texel.cb, v, at, buf, 0);
    dkQueueSubmitCommands(g_texel.q, dkCmdBufFinishList(g_texel.cb));
    dkQueueWaitIdle(g_texel.q);
    g_texel.bad = dkQueueIsInErrorState(g_texel.q);
    if (g_texel.bad) {
        O2N_ERR("NVN: the texel read queue is lost to a GPU fault while it copied texture %u; "
                "this read fails, and the ones after it go on the game's first queue",
                slot);
    }
    return !g_texel.bad;
}

/* The bytes of region rg in a format, rows without gaps; 0: not one to
   copy. */
static uint64_t texel_region_bytes(uint32_t format, const NvnCopyRegion *rg)
{
    const O2nNvnFormat *const f = o2n_nvn_format(format);
    uint32_t bw = 1, bh = 1;
    const uint64_t bpb = f ? o2n_dk_format_block(f->image, &bw, &bh) : 0;
    const uint64_t blocks = (uint64_t)(((uint32_t)rg->width + bw - 1) / bw) *
                            (((uint32_t)rg->height + bh - 1) / bh);
    return blocks * bpb * (uint64_t)rg->depth;
}

/* NC_TEXELS: region rg of texture slot, read into dst or written from src.
   For nvn.c bl_check a read also copies the raw_len bytes of the texture's
   storage at raw_src to raw, right after the GPU's copy and before any other
   work is sent; the check compares the two. */
static uint32_t texels(uint32_t slot, bool read, const NvnView *view, const NvnCopyRegion *rg,
                       const void *src, void *dst, uint64_t raw_src, uint64_t raw_len, void *raw)
{
    const char *const what = read ? "read" : "write";
    const NvnTexHost *const h = nvn_tex_host(slot);
    NvnQueueHost *const q = first_queue();
    RecTarget t = {.tex = slot};
    if (view) {
        t.view = *view;
    }
    const bool region = rg && rg->width > 0 && rg->height > 0 && rg->depth > 0;
    const bool memory = read ? dst != NULL : src != NULL;
    DkImageView v;
    if (!h || !h->ok || !q || !region || !memory || !target_view(&t, &v)) {
        ONCE("NVN: skipped: a texel %s on texture %u, which needs an image, a queue of the game "
             "and a region that is not empty",
             what, slot);
        return k_fail;
    }
    const uint64_t bytes =
        texel_region_bytes(t.view.set & NVN_VIEW_FORMAT ? t.view.format : h->format, rg);
    if (!bytes || bytes > TEXEL_STAGING_MAX) {
        ONCE("NVN: texel %s left out: texture %u in format 0x%x, 0x%lx bytes at once",
             what, slot, h->format, (unsigned long)bytes);
        return k_fail;
    }
    if (!texel_staging(bytes, read)) {
        return k_fail;
    }
    uint8_t *const staging = dkMemBlockGetCpuAddr(g_texel.staging);
    const DkCopyBuf buf = {dkMemBlockGetGpuAddr(g_texel.staging), 0, 0}; /* packed rows */
    DkImageRect at = rect(rg);
    at.z += view_slice(&t);
    if (!read) {
        memcpy(staging, src, bytes);
        __asm__ volatile("dsb sy" ::: "memory");
    }
    if (!read || !texel_queue()) {
        texel_copy_game(q, read, &buf, &v, &at);
    } else if (!texel_copy_own(slot, &buf, &v, &at)) {
        return k_fail;
    }
    if (read) {
        memcpy(dst, staging, bytes);
    }
    if (read && raw && raw_src && raw_len) {
        void *const storage = (void *)(uintptr_t)raw_src;
        armDCacheFlush(storage, raw_len); /* the pool may be CPU-cached */
        memcpy(raw, storage, raw_len);
    }
    return 0;
}

/* The totals the frame trace splits a replay's time by. */
typedef struct {
    uint64_t cpu;                  /* this thread's ticks on a core */
    uint64_t ring;                 /* waits for command memory */
    uint64_t handoff, handoffs;    /* hand-offs to the GPU */
    uint64_t block, blocks;        /* GPU blocks made */
    uint64_t load, loads, reading; /* shader loads, their shader pack reads */
} ReplaySplit;

static ReplaySplit replay_split(void)
{
    ReplaySplit s = {
        .ring = g_ringwait_ticks,
        .handoff = g_handoff_ticks,
        .handoffs = g_handoff_n,
        .block = g_blk_ticks,
        .blocks = g_nvn_blocks_made,
        .load = g_ld_ticks,
        .loads = g_ld_n,
        .reading = g_ld_read_ticks,
    };
    (void)svcGetInfo(&s.cpu, InfoType_ThreadTickCount, CUR_THREAD_HANDLE, UINT64_MAX);
    return s;
}

static uint64_t gained(uint64_t from, uint64_t to)
{
    return to > from ? to - from : 0;
}

static uint32_t gained_us(uint64_t from, uint64_t to)
{
    return (uint32_t)(armTicksToNs(gained(from, to)) / 1000u);
}

/* The queue slot a call names in a[0], 0 for none. */
static uint32_t call_queue_slot(const NvnCall *c)
{
    const uint32_t slot = (uint32_t)c->a[0];
    return slot <= NVN_MAX_QUEUES ? slot : 0;
}

/* The same as a queue, NULL while it is not open. */
static NvnQueueHost *call_queue(const NvnCall *c)
{
    const uint32_t slot = call_queue_slot(c);
    return slot && g_nvn.queues[slot - 1].q ? &g_nvn.queues[slot - 1] : NULL;
}

/* NC_SUBMIT, with the replay's time for the frame trace and, while a round
   of it runs, what that time went to. */
static uint32_t call_submit(NvnCall *c)
{
    const bool trace = nvn_ft_active();
    ReplaySplit a = {0};
    if (trace) {
        a = replay_split();
    }
    const uint32_t slot = call_queue_slot(c), n = (uint32_t)c->a[1];
    const uint64_t t0 = armGetSystemTick();
    const uint32_t r = slot ? submit(slot, n, c->p[0], (uint32_t)c->a[2]) : k_fail;
    nvn_ft_service(NVN_FT_SV_REPLAY, n, gained_us(t0, armGetSystemTick()));
    if (trace) {
        const ReplaySplit b = replay_split();
        nvn_ft_service(NVN_FT_SV_CPU, gained_us(a.cpu, b.cpu), gained_us(a.ring, b.ring));
        nvn_ft_service(NVN_FT_SV_GPU,
                       NVN_FT_NUS(gained(a.handoffs, b.handoffs), gained_us(a.handoff, b.handoff)),
                       NVN_FT_NUS(gained(a.blocks, b.blocks), gained_us(a.block, b.block)));
        nvn_ft_service(NVN_FT_SV_LOAD,
                       NVN_FT_NUS(gained(a.loads, b.loads), gained_us(a.load, b.load)),
                       gained_us(a.reading, b.reading));
    }
    return r;
}

/* Signals a fence on the queue and sends it. dkQueueSignalFence only writes
   to the queue's own commands, and a CPU wait on a fence that was not sent
   never ends; nvnQueueFlush does nothing here, as every submit flushes. */
static void queue_fence(NvnQueueHost *q, DkFence *f)
{
    l2_wait_list(q);
    dkQueueSignalFence(q->q, f, true);
    queue_flush(q->q);
}

/* Fences sync i on queue q, and tells the game threads. */
static void sync_fence(NvnQueueHost *q, uint32_t i)
{
    NvnSyncHost *s = &g_nvn.syncs[i];
    queue_fence(q, &s->fence);
    sync_publish(s, (uint32_t)(q - g_nvn.queues));
    __atomic_store_n(&s->state, 1, __ATOMIC_RELEASE);
}

/* The sync of slot number `slot`, NULL for none. */
static NvnSyncHost *call_sync(uint64_t slot)
{
    const uint32_t i = (uint32_t)slot - 1;
    return i < NVN_MAX_SYNCS ? &g_nvn.syncs[i] : NULL;
}

/* NC_QUEUE_FENCE and NC_QUEUE_WAIT: queue a[0], sync a[1]. */
static uint32_t call_queue_fence(NvnCall *c)
{
    NvnQueueHost *const q = call_queue(c);
    NvnSyncHost *const s = call_sync(c->a[1]);
    if (q && s) {
        sync_fence(q, (uint32_t)(s - g_nvn.syncs));
    }
    return 0;
}

static uint32_t call_queue_wait(NvnCall *c)
{
    NvnQueueHost *const q = call_queue(c);
    NvnSyncHost *const s = call_sync(c->a[1]);
    if (q && s && s->state == 1) { /* there is a fence in it */
        dkQueueWaitFence(q->q, &s->fence);
        queue_sent(q->q);
    }
    return 0;
}

/* NC_SYNC_SIGNAL: a sync for work the runtime did itself (a movie frame
   written with NC_TEXELS, which waited for the queue): a fence after that
   copy, on the same queue. */
static uint32_t call_sync_signal(NvnCall *c)
{
    NvnQueueHost *const q = first_queue();
    NvnSyncHost *const s = call_sync(c->a[0]);
    if (!q || !s) {
        return k_fail;
    }
    sync_fence(q, (uint32_t)(s - g_nvn.syncs));
    return 0;
}

/* NC_SYNC_FINI: nvnSyncFinalize, queued after the work that names the sync. */
static uint32_t call_sync_fini(NvnCall *c)
{
    const uint64_t slot = c->a[0];
    if (!slot || slot > NVN_MAX_SYNCS) {
        return k_fail;
    }
    __atomic_store_n(&g_nvn.syncs[slot - 1].used, 0, __ATOMIC_RELEASE);
    return 0;
}

/* NC_QUEUE_FINISH: a[1] 0 fences the queue; then, as with 1, one slice of the
   wait. 1: the GPU has not passed it yet, the caller asks again. */
static uint32_t call_finish(NvnCall *c)
{
    NvnQueueHost *const q = call_queue(c);
    if (!q) {
        return 0;
    }
    DkFence *const f = &g_rings[queue_index(q)].finish;
    if (!c->a[1]) {
        queue_fence(q, f);
    }
    const bool passed = dkFenceWait(f, (int64_t)NVN_WAIT_SLICE_NS) == DkResult_Success;
    if (passed) {
        ts_poll(); /* the game may read its reports next */
    }
    return !passed;
}

/* NC_SYNC_POLL in its turn. */
static uint32_t call_sync_poll(NvnCall *c)
{
    uint64_t ns = c->a[1];
    if (ns && g_req.deferred) {
        /* It let later work go first (sync_wait_defer): that was waiting,
           too. */
        const uint64_t age = req_age_ns();
        ns = age < ns ? ns - age : 0;
    }
    const uint32_t r = sync_poll((uint32_t)c->a[0], ns, c->a[2] != 0);
    if (r == NVN_SYNC_ALREADY_SIGNALED) {
        /* The game fences a sync after its submits, so every report before
           it is done: converted before the game reads it. */
        ts_poll();
    }
    return r;
}

/* NC_POOL_BLOCK: a[1] says what is asked for pool slot a[0]. */
static uint32_t call_pool(NvnCall *c)
{
    const uint32_t slot = (uint32_t)c->a[0];
    const bool valid = slot && slot <= NVN_MAX_POOLS;
    switch (c->a[1]) {
    case 2: /* nvnMemoryPoolInitialize: memory never written goes back */
        if (valid) {
            gb_give_pool(slot);
        }
        return 0;
    case 3: /* gpu_pool_premap: a block ahead of time, if the budget has room */
        if (valid) {
            pool_premap(slot);
        }
        return 0;
    default: /* 0: its block now; else the block goes away */
        return pool_block(slot, c->a[1] != 0);
    }
}

static uint32_t call_vmap(NvnCall *c)
{
    const uint32_t slot = (uint32_t)c->a[0];
    if (!slot || slot > NVN_MAX_POOLS) {
        return k_fail;
    }
    (void)pool_block(slot, false); /* the range; none if page mapping failed its test */
    return o2n_nvn_vmap(slot, c->p[0], (uint32_t)c->a[1]);
}

static uint32_t call_range(NvnCall *c)
{
    const uint32_t slot = (uint32_t)c->a[0];
    uint64_t gpu = range_gpu(slot, c->a[1], c->a[2], (c->a[4] & NVN_RANGE_DATA) != 0);
    if (!gpu && (c->a[4] & NVN_RANGE_STANDIN)) {
        gpu = standin_gpu(slot, c->a[1], c->a[2]);
    }
    c->a[3] = gpu;
    return gpu ? 0 : k_fail;
}

/* NC_PROG_BLOCK: a[0] is the block of program slots the game needs next. */
static uint32_t call_prog_block(NvnCall *c)
{
    const uint32_t i = (uint32_t)c->a[0];
    if (i >= NVN_PROG_BLOCKS || g_nvn.prog[i]) {
        return 0;
    }
    NvnProgHost *block = calloc(NVN_PROG_BLOCK, sizeof(*block));
    if (!block) {
        return k_fail;
    }
    __atomic_store_n(&g_nvn.prog[i], block, __ATOMIC_RELEASE);
    return 0;
}

/* NC_PROG_FREE. The code of its shaders stays in its block. A queue may still
   have the program bound, so its slot is free only once this ran. */
static void prog_free(NvnProgHost *p)
{
    prog_unload(p);
    g_prog_gen++;
    __atomic_store_n(&p->used, 0, __ATOMIC_RELEASE);
}

/* NC_SHADER_POOL: the shaders found in a pool, a[0] of them at p[0]. The game
   has not set them (yet), so unlike for NC_SHADER_SEEN none is prefetched.
   a[2] gets how much memory of the pool in slot a[1] that gave back. */
static uint32_t call_shader_pool(NvnCall *c)
{
    static const NvnPoolHost none; /* of which nothing goes back */
    const uint64_t slot = c->a[1];
    const NvnPoolHost *const pool = slot && slot <= NVN_MAX_POOLS ? &g_nvn.pools[slot - 1] : &none;
    const uint64_t dropped = pool->back.dropped;
    const NvnPrekey *s = c->p[0];
    for (uint64_t left = s ? c->a[0] : 0; left; left--, s++) {
        if (c1_keep(s->key, s->cpu, s->ncode, s->c1a)) {
            shader_seen(s->cpu, s->ncode);
        }
    }
    c->a[2] = pool->back.dropped - dropped;
    return 0;
}

/* NC_GUARD_TEST: a block with storage off a page boundary. libnx's
   nvMapCreate refuses that before any system call and deko3d reports it with
   diagAbortWithResult, which a guard that works turns into NULL. */
static uint32_t call_guard_test(NvnCall *c)
{
    (void)c;
    static _Alignas(0x1000) uint8_t storage[0x2000];
    if (!g_nvn.dev) {
        return k_fail;
    }
    DkMemBlockMaker mm;
    dkMemBlockMakerDefaults(&mm, g_nvn.dev, 0x1000);
    mm.storage = storage + 0x10;
    const uint32_t hits = g_guard_expected_hits;
    g_guard_expected = true;
    DkMemBlock mb = memblock_create(&mm);
    g_guard_expected = false;
    if (mb) {
        dkMemBlockDestroy(mb);
        return k_fail;
    }
    return g_guard_expected_hits == hits + 1 ? 0 : k_fail;
}

/* What call c may have to wait for before it runs. */
static void call_order(const NvnCall *c)
{
    if (g_sa_n && !sync_ahead_free(c)) {
        sync_ahead_settle();
    }
    if (__atomic_load_n(&g_nvn_fa.pending, __ATOMIC_RELAXED) && !frame_ahead_free(c)) {
        frame_ahead_settle(c->op);
    }
    if (g_serialize == 2 && g_serialize_sent) {
        /* gpu_serialize = calls: all but the calls that make up a frame. */
        const uint32_t frame = 1u << NC_SUBMIT | 1u << NC_QUEUE_FENCE | 1u << NC_QUEUE_WAIT |
                               1u << NC_QUEUE_FINISH | 1u << NC_SYNC_POLL | 1u << NC_PRESENT;
        if (c->op >= 32 || !(frame >> c->op & 1)) {
            serialize_wait();
        }
    }
    if (pp_any()) {
        pp_hazard(c);
    }
}

static uint32_t call_present(NvnCall *c)
{
    return present_run(c);
}

/* NC_TEX_FINI: nvnTextureFinalize, queued like it. Commands recorded before
   may still be submitted, so tex_fini keeps the image for them. */
static uint32_t call_tex_fini(NvnCall *c)
{
    const uint32_t slot = (uint32_t)c->a[0];
    const uint32_t r = nvn_tex_host(slot) ? 0 : k_fail;
    tex_fini(slot);
    return r;
}

static uint32_t call_texels(NvnCall *c)
{
    return texels((uint32_t)c->a[1], c->a[2] != 0, c->p[0], c->p[1], c->p[2], c->out[0], c->a[3],
                  c->a[4], c->out[1]);
}

static uint32_t call_prog_free(NvnCall *c)
{
    NvnProgHost *const p = nvn_prog_host((uint32_t)c->a[0]);
    if (p) {
        prog_free(p);
    }
    return 0;
}

/* The game has set shader a[3]: its code is at a[0], a[1] bytes with the
   constants from +a[2] on. With a[4] that memory can go back. */
static uint32_t call_shader_seen(NvnCall *c)
{
    const uint64_t code = c->a[0], size = c->a[1], key = c->a[3];
    if (c1_keep(key, code, size, c->a[2]) && c->a[4]) {
        shader_seen(code, size);
    }
    pf_request(key);
    return 0;
}

static uint32_t call_device(NvnCall *c)
{
    return make_device((uint32_t)c->a[0], (uint32_t)c->a[1]);
}

static uint32_t call_device_reset(NvnCall *c)
{
    (void)c;
    return device_reset();
}

static uint32_t call_queue_init(NvnCall *c)
{
    const uint32_t slot = call_queue_slot(c);
    return slot ? queue_init(slot, (uint32_t)c->a[1]) : k_fail;
}

static uint32_t call_queue_fini(NvnCall *c)
{
    const uint32_t slot = call_queue_slot(c);
    return slot ? queue_fini(slot) : k_fail;
}

static bool call_names_window(const NvnCall *c)
{
    return c->a[0] && c->a[0] <= NVN_MAX_WINDOWS;
}

static uint32_t call_win_init(NvnCall *c)
{
    return call_names_window(c) ? win_init((uint32_t)c->a[0]) : k_fail;
}

static uint32_t call_win_fini(NvnCall *c)
{
    return call_names_window(c) ? win_fini((uint32_t)c->a[0]) : k_fail;
}

/* What runs each call of nvn.c's (NC_*), on the service thread. */
static uint32_t (*const k_calls[])(NvnCall *) = {
    [NC_DEVICE] = call_device,
    [NC_DEVICE_RESET] = call_device_reset,
    [NC_QUEUE_INIT] = call_queue_init,
    [NC_QUEUE_FINI] = call_queue_fini,
    [NC_WIN_INIT] = call_win_init,
    [NC_WIN_FINI] = call_win_fini,
    [NC_SUBMIT] = call_submit,
    [NC_PRESENT] = call_present,
    [NC_QUEUE_FENCE] = call_queue_fence,
    [NC_QUEUE_WAIT] = call_queue_wait,
    [NC_QUEUE_FINISH] = call_finish,
    [NC_SYNC_POLL] = call_sync_poll,
    [NC_SYNC_SIGNAL] = call_sync_signal,
    [NC_SYNC_FINI] = call_sync_fini,
    [NC_TEX_INIT] = tex_init,
    [NC_TEX_FINI] = call_tex_fini,
    [NC_TEXELS] = call_texels,
    [NC_SAMPLER_DESC] = sampler_desc,
    [NC_POOL_BLOCK] = call_pool,
    [NC_VMAP] = call_vmap,
    [NC_RANGE] = call_range,
    [NC_PROG_BLOCK] = call_prog_block,
    [NC_PROG_FREE] = call_prog_free,
    [NC_SHADER_SEEN] = call_shader_seen,
    [NC_SHADER_POOL] = call_shader_pool,
    [NC_GUARD_TEST] = call_guard_test,
};

/* One NVN service call. */
static uint32_t service_call(NvnCall *c)
{
    enum { KINDS = sizeof(k_calls) / sizeof(k_calls[0]) };
    call_order(c);
    if (c->op < KINDS && k_calls[c->op]) {
        c->result = k_calls[c->op](c);
    } else {
        O2N_ERR("NVN: the service thread has no call %u", c->op);
        c->result = k_fail;
    }
    return c->result;
}

/* --- pool memory and RAM compression (supervisor thread) --------------------
   The GPU reads a pool only through deko3d memory blocks: one over the whole
   pool (h->mb) or one for each window (h->win). RAM compression keeps its
   hands off all pool memory, or, with zram_pools, off the parts the GPU may
   read (gpu_pool_parts). The service thread makes the blocks: gpu_commit maps
   the memory, then the block is made, then it is put into its pool. */

typedef void SpanFn(void *ctx, uint64_t addr, uint64_t size);

static uint64_t pool_addr(const NvnPoolHost *h)
{
    return (uint64_t)(uintptr_t)h->cpu;
}

void o2n_nvn_pool_spans(void (*fn)(void *ctx, uint64_t addr, uint64_t size), void *ctx)
{
    uint32_t s = 0;
    for (const NvnPoolHost *h; (h = next_pool(&s)) != NULL;) {
        if (h->cpu && h->size) {
            fn(ctx, pool_addr(h), h->size);
        }
    }
}

void o2n_nvn_gpu_pools_on(bool on)
{
    g_gpu_pools_on = on;
}

/* The memory of the block being made, which no pool shows yet. It stays until
   the next block, and by then this one is in its pool. seq is odd while the
   service thread writes, so that the supervisor never takes half of it. */
static struct {
    uint32_t seq;
    uint64_t lo, hi;
} g_gpu_pend;

/* Service thread, before gpu_commit looks at the chunks: the full fence at
   the end keeps its reads of their states after this. */
static void gpu_pend_set(uint64_t addr, uint64_t size)
{
    const uint32_t odd = g_gpu_pend.seq + 1u;
    __atomic_store_n(&g_gpu_pend.seq, odd, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(&g_gpu_pend.lo, addr, __ATOMIC_RELAXED);
    __atomic_store_n(&g_gpu_pend.hi, addr + size, __ATOMIC_RELAXED);
    __atomic_store_n(&g_gpu_pend.seq, odd + 1u, __ATOMIC_SEQ_CST);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
}

static bool gpu_pend_get(uint64_t *lo, uint64_t *hi)
{
    uint32_t before, after;
    do {
        before = __atomic_load_n(&g_gpu_pend.seq, __ATOMIC_SEQ_CST);
        *lo = __atomic_load_n(&g_gpu_pend.lo, __ATOMIC_RELAXED);
        *hi = __atomic_load_n(&g_gpu_pend.hi, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        after = __atomic_load_n(&g_gpu_pend.seq, __ATOMIC_RELAXED);
    } while ((before & 1u) || before != after);
    return *lo < *hi;
}

/* Must all of the pool stay as it is? So when the GPU may reach it past its
   windows, or when the runtime itself reads it. */
static bool gpu_pool_whole(const NvnPoolHost *h)
{
    if (__atomic_load_n(&h->mb, __ATOMIC_ACQUIRE) || h->virt.alias || h->virt.pool ||
        __atomic_load_n(&h->cmdmem, __ATOMIC_RELAXED)) {
        return true;
    }
    return (h->flags & (NVN_POOL_PHYSICAL | NVN_POOL_VIRTUAL | NVN_POOL_SHADER_CODE)) ||
           ((pool_addr(h) | h->size) & 0xFFF);
}

/* Gives fn the parts of the pool the GPU may read that touch [lo, hi).
   Without fn it stops at the first. Returns whether there is one. */
static bool gpu_pool_parts(const NvnPoolHost *h, uint64_t lo, uint64_t hi, SpanFn *fn, void *ctx)
{
    const uint64_t base = pool_addr(h), end = base + h->size;
    lo = lo > base ? lo : base;
    hi = hi < end ? hi : end;
    if (lo >= hi) {
        return false;
    }
    /* The windows first: gpu_pool_whole is asked after them. */
    NvnRange **win = __atomic_load_n(&h->part.win, __ATOMIC_ACQUIRE);
    if (gpu_pool_whole(h)) {
        if (fn) {
            fn(ctx, base, h->size);
        }
        return true;
    }
    const uint64_t count = win ? __atomic_load_n(&h->part.nwin, __ATOMIC_RELAXED) : 0;
    const uint64_t last = (hi - 1 - base) >> NVN_RANGE_SHIFT;
    bool any = false;
    for (uint64_t w = (lo - base) >> NVN_RANGE_SHIFT; w <= last && w < count; w++) {
        if (!__atomic_load_n(&win[w], __ATOMIC_ACQUIRE)) {
            continue;
        }
        if (!fn) {
            return true;
        }
        any = true;
        const uint64_t at = base + (w << NVN_RANGE_SHIFT), left = end - at;
        fn(ctx, at, left < 1ull << NVN_RANGE_SHIFT ? left : 1ull << NVN_RANGE_SHIFT);
    }
    return any;
}

/* The memory RAM compression must not touch. */
void o2n_nvn_gpu_spans(void (*fn)(void *ctx, uint64_t addr, uint64_t size), void *ctx)
{
    const bool whole = !g_gpu_pools_on; /* not known by their parts */
    if (whole) {
        o2n_nvn_pool_spans(fn, ctx);
        return;
    }
    uint64_t lo, hi;
    if (gpu_pend_get(&lo, &hi)) {
        fn(ctx, lo, hi - lo);
    }
    uint32_t s = 0;
    for (const NvnPoolHost *h; (h = next_pool(&s)) != NULL;) {
        if (h->cpu && h->size) {
            gpu_pool_parts(h, 0, UINT64_MAX, fn, ctx);
        }
    }
}

/* The same for one range; *pool: it touches pool memory, held or not. */
bool o2n_nvn_gpu_held(uint64_t addr, uint64_t size, bool *pool)
{
    const uint64_t end = addr + size;
    const bool parts = g_gpu_pools_on;
    uint64_t lo, hi;
    /* The block being made before the pools: it may get into its pool in
       between, never out of both. */
    if (parts && gpu_pend_get(&lo, &hi) && addr < hi && lo < end) {
        *pool = true;
        return true;
    }
    *pool = false;
    uint32_t s = 0;
    for (const NvnPoolHost *h; (h = next_pool(&s)) != NULL;) {
        const uint64_t base = pool_addr(h);
        if (!base || !h->size || addr >= base + h->size || base >= end) {
            continue;
        }
        *pool = true;
        if (!parts || gpu_pool_parts(h, addr, end, NULL, NULL)) {
            return true;
        }
    }
    return false;
}

/* --- the memory status (supervisor thread, at each status tick) --------------
   The pool table and the census are read without the service thread: pools
   come and go rarely, and a torn read only skews one line. */

#define IN_MIB(x) ((unsigned long)((x) >> 20))
#define ZERO_SAMPLE_STRIDE 61 /* chunks; not a power of two, so not always a window's first */
#define ZERO_SAMPLE_PAGE 0x1000u

static unsigned long percent(uint64_t part, uint64_t of)
{
    return of ? UL(part * 100 / of) : 0;
}

/* One census's lines, for textures and for buffers. "ends at" is an offset
   within one pool: the highest one where pools share the census. */
static void census_print(const char *name, const NvnCensus *k)
{
    if (k->tex) {
        static const char *const k_side[] = {"up to 256", ", 512",  ", 1K",
                                             ", 2K",      ", 4K",   ", more"};
        _Static_assert(sizeof(k_side) / sizeof(k_side[0]) ==
                           sizeof(k->side_bytes) / sizeof(k->side_bytes[0]),
                       "a name for each size");
        char sides[192];
        Text t = text_in(sides, sizeof(sides));
        for (uint32_t i = 0; i < sizeof(k_side) / sizeof(k_side[0]); i++) {
            text_add(&t, "%s %lu", k_side[i], IN_MIB(k->side_bytes[i]));
        }
        O2N_INFO("memory: %s textures: %lu made (%lu MiB) and %lu MiB of them freed, so %lu live; "
                 "the highest ends at %lu MiB. In MiB: with mip levels %lu, compressible %lu; by "
                 "the largest side %s",
                 name, UL(k->tex), IN_MIB(k->tex_bytes), IN_MIB(k->tex_freed_bytes),
                 UL(k->tex - k->tex_freed), IN_MIB(k->tex_high), IN_MIB(k->tex_mipped_bytes),
                 IN_MIB(k->tex_compressible_bytes), sides);
    }
    if (k->buf) {
        const uint64_t live = k->buf - k->buf_freed;
        O2N_INFO("memory: %s buffers: %lu alive of %lu; of %lu MiB in all %lu MiB were freed, and "
                 "the highest ends at %lu MiB",
                 name, UL(live), UL(k->buf), IN_MIB(k->buf_bytes), IN_MIB(k->buf_freed_bytes),
                 IN_MIB(k->buf_high));
    }
}

/* A trial of what RAM compression would gain outside the pools: the sampled
   chunks there are packed with LZ4 as it would store them (64 KiB blocks in
   whole 4 KiB pages). A hash of each tells how many are still the same at the
   next status line, as only those are worth it. */
static struct {
    struct {
        uint64_t chunks, raw, stored, small; /* small: they shrank below 3/4 */
        uint64_t seen, same;                 /* since the last status line */
    } sum;
    struct {
        uint32_t id, hash; /* id: chunk index + 1 */
    } was[4096];
    uint8_t out[O2N_LZ4_MAX_IN];               /* the compressor's: its result, */
    uint16_t tab[1u << O2N_LZ4_HASH_LOG];      /* its table */
} g_trial;

/* Chunk idx of the game's memory, n bytes at p. */
static void trial_chunk(uint64_t idx, const uint8_t *p, size_t n)
{
    const size_t packed = o2n_lz4_compress(p, n, g_trial.out, n * 3 / 4, g_trial.tab);
    g_trial.sum.chunks++;
    g_trial.sum.raw += n;
    /* Two bytes in front of the data hold its length. */
    g_trial.sum.stored += packed ? O2N_ALIGN_UP((uint64_t)packed + 2, 0x1000ull) : n;
    g_trial.sum.small += packed != 0;
    uint64_t h = 0xcbf29ce484222325ull; /* FNV-1a, a word at a time */
    for (size_t i = 0; i + sizeof(uint64_t) <= n; i += sizeof(uint64_t)) {
        uint64_t w;
        memcpy(&w, p + i, sizeof(w));
        h = (h ^ w) * 0x100000001b3ull;
    }
    const uint32_t id = (uint32_t)idx + 1, hash = (uint32_t)(h ^ h >> 32);
    const uint32_t slot = (uint32_t)(idx / ZERO_SAMPLE_STRIDE) & 4095;
    if (g_trial.was[slot].id == id) {
        g_trial.sum.seen++;
        g_trial.sum.same += g_trial.was[slot].hash == hash;
    }
    g_trial.was[slot].id = id;
    g_trial.was[slot].hash = hash;
}

static void trial_clear(void)
{
    memset(&g_trial.sum, 0, sizeof(g_trial.sum));
}

static void trial_log(void)
{
    if (!g_trial.sum.chunks) {
        return;
    }
    O2N_INFO_LONG("memory: compression trial outside the pools, with LZ4 in blocks of 64 KiB kept "
                  "in pages of 4 KiB: %lu chunks not all zero (%lu MiB) come to %lu%% of their "
                  "size; %lu%% of them get below 3/4. Of %lu there at the status line before, "
                  "%lu%% are unchanged",
                  UL(g_trial.sum.chunks), IN_MIB(g_trial.sum.raw),
                  percent(g_trial.sum.stored, g_trial.sum.raw),
                  percent(g_trial.sum.small, g_trial.sum.chunks), UL(g_trial.sum.seen),
                  percent(g_trial.sum.same, g_trial.sum.seen));
    trial_clear();
}

/* The pools of the memory looked at, by address, and how far a walk upwards
   has come. */
static struct {
    uint32_t slot[NVN_MAX_POOLS];
    uint32_t n, at;
} g_ms_pools;

static int ms_pool_cmp(const void *x, const void *y)
{
    const uint64_t a = pool_addr(&g_nvn.pools[*(const uint32_t *)x - 1]);
    const uint64_t b = pool_addr(&g_nvn.pools[*(const uint32_t *)y - 1]);
    return (a > b) - (a < b);
}

static void ms_pools_begin(void)
{
    g_ms_pools.n = g_ms_pools.at = 0;
}

static void ms_pools_sort(void)
{
    qsort(g_ms_pools.slot, g_ms_pools.n, sizeof(g_ms_pools.slot[0]), ms_pool_cmp);
}

/* Is addr in one of them? Asked with rising addresses. */
static bool ms_in_pool(uint64_t addr)
{
    for (; g_ms_pools.at < g_ms_pools.n; g_ms_pools.at++) {
        const NvnPoolHost *h = &g_nvn.pools[g_ms_pools.slot[g_ms_pools.at] - 1];
        if (addr < pool_addr(h) + h->size) {
            return addr >= pool_addr(h);
        }
    }
    return false;
}

/* Is it safe to sample game memory now? Pages can be missing: compressed or
   given back, lent to an IPC call, or moved away by MapMemory (thread stacks).
   Reading one raises an exception, and the kernel handles those one thread
   after another. If a game thread is in there already, waiting for the
   supervisor to find memory, the sampling supervisor would line up behind it,
   and no memory would ever be found. So there is no sampling
     - while a game thread waits, or did since the last status line;
     - below O2N_RPACE_LOW of free memory, the last band of the pace, where a
       wait can begin at any time (512 MiB, where the reclaim starts, would be
       too strict: games run below it for hours);
   and sampling that is under way ends when a wait begins. */
typedef struct {
    uint64_t waits;
    bool waited; /* since the last status line */
    bool low;
} SampleGate;

static SampleGate sample_gate(void)
{
    static uint64_t waits_last;
    SampleGate g = {.waits = __atomic_load_n(&g_o2n_commit.oom_waits, __ATOMIC_ACQUIRE)};
    g.waited = g.waits != waits_last;
    waits_last = g.waits;
    u64 total = 0, used = 0;
    svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    g.low = total < used + O2N_RPACE_LOW;
    return g;
}

static bool sample_thread_waits(void)
{
    return __atomic_load_n(&g_o2n_commit.oom_want, __ATOMIC_ACQUIRE) != 0;
}

static bool sample_must_stop(const SampleGate *g)
{
    return sample_thread_waits() ||
           __atomic_load_n(&g_o2n_commit.oom_waits, __ATOMIC_ACQUIRE) != g->waits;
}

/* A sampled chunk, copied out with the safe read. */
static uint8_t g_own_buf[O2N_LZ4_MAX_IN] __attribute__((aligned(16)));

static uint32_t own_zero_pages(void)
{
    uint32_t zero = 0;
    for (size_t page = 0; page < sizeof(g_own_buf); page += ZERO_SAMPLE_PAGE) {
        const uint64_t *w = (const uint64_t *)(g_own_buf + page);
        const uint64_t *const end = w + ZERO_SAMPLE_PAGE / sizeof(*w);
        while (w < end && !*w) {
            w++;
        }
        zero += w == end;
    }
    return zero;
}

/* For a game without lazy memory (it maps its memory itself), with
   Diagnostics: how much of its own memory lies outside the NVN pools and what
   compressing it could save, from one 64 KiB chunk in ZERO_SAMPLE_STRIDE of
   its plain memory. */
static void own_census(bool final)
{
    const bool can = g_o2n_gfx.diagnostics && o2n_commit_safe_reads() &&
                     __atomic_load_n(&g_gb_up, __ATOMIC_ACQUIRE);
    if (!can) {
        return;
    }
    const SampleGate gate = sample_gate();
    if (sample_thread_waits() || (!final && (gate.waited || gate.low))) {
        O2N_INFO("memory: no look at the game's own memory this time: one of its threads waited "
                 "for memory, or less than 128 MiB were free");
        return;
    }
    const uint64_t lo = g_o2n_gb.base, hi = lo + g_o2n_gb.size;
    ms_pools_begin();
    uint32_t s = 0;
    for (const NvnPoolHost *h; (h = next_pool(&s)) != NULL;) {
        if (pool_addr(h) >= lo && pool_addr(h) < hi) {
            g_ms_pools.slot[g_ms_pools.n++] = s;
        }
    }
    ms_pools_sort();
    const uint64_t chunk = sizeof(g_own_buf), step = ZERO_SAMPLE_STRIDE * chunk;
    const uint32_t chunk_pages = sizeof(g_own_buf) / ZERO_SAMPLE_PAGE;
    uint64_t mapped = 0, seen = 0, pooled = 0, pages = 0, zero = 0;
    bool stopped = false;
    for (uint64_t at = lo, end; at < hi && !stopped; at = end) {
        MemoryInfo mi;
        u32 pi;
        if (R_FAILED(svcQueryMemory(&mi, &pi, at)) || mi.addr + mi.size <= at) {
            break;
        }
        end = mi.addr + mi.size < hi ? mi.addr + mi.size : hi;
        if (mi.type != 0x05 /* Normal */ || !(mi.perm & Perm_R) || mi.attr) {
            continue;
        }
        mapped += end - at;
        for (uint64_t a = lo + (at - lo + step - 1) / step * step; a + chunk <= end; a += step) {
            const bool in_pool = ms_in_pool(a);
            if (sample_must_stop(&gate)) {
                stopped = true;
                break;
            }
            if (in_pool) {
                seen++;
                pooled++;
                continue;
            }
            if (o2n_safe_copy(g_own_buf, (const void *)(uintptr_t)a, chunk) != 0) {
                continue; /* unmapped since the query */
            }
            seen++;
            const uint32_t z = own_zero_pages();
            pages += chunk_pages;
            zero += z;
            if (z < chunk_pages) {
                trial_chunk((a - lo) / chunk, g_own_buf, chunk);
            }
        }
    }
    O2N_INFO("memory: the game has %lu MiB mapped of its own; %lu of the %lu chunks looked at (1 "
             "in %u) are in NVN pools, which leaves about %lu MiB for other things, %lu%% of it "
             "zero pages%s%s",
             IN_MIB(mapped), UL(pooled), UL(seen), ZERO_SAMPLE_STRIDE,
             IN_MIB(seen ? mapped / seen * (seen - pooled) : 0), percent(zero, pages),
             final ? "; final" : "",
             stopped ? "; the look ended early, since a thread of the game had to wait for memory"
                     : "");
    trial_log();
}

/* A chunk marked mapped can still not be readable, and the read would fault:
   only what QueryMemory shows as readable plain memory, as the reclaim's
   prescan does (reclaim.c scan_all_zero). Mapped for the GPU (DeviceShared to
   the kernel) or uncached is still plain memory, IPC-locked or borrowed is
   not. A chunk over two of the kernel's blocks is passed over. */
static bool ms_readable(uint64_t a, uint64_t n)
{
    u32 page;
    MemoryInfo mi;
    const Result rc = svcQueryMemory(&mi, &page, a);
    if (R_FAILED(rc) || a + n > mi.addr + mi.size) {
        return false;
    }
    const u32 harmless = MemAttr_IsDeviceMapped | MemAttr_IsUncached;
    if (!(mi.perm & Perm_R) || (mi.attr & ~harmless)) {
        return false;
    }
    return mi.type == 0x05 /* Normal */ ||
           (mi.type == MemType_ModuleCodeMutable && o2n_heap_inside(a, n));
}

/* The pools with lines of their own: the first ones of 1 MiB and more. */
enum { MS_LISTED = 8 };
typedef struct {
    struct {
        uint32_t slot;
        uint64_t lo, hi;
        uint64_t pages, zero; /* sampled */
    } pool[MS_LISTED];
    uint32_t n;
    uint64_t pages, zero, unread; /* outside all pools */
} MsSample;

static bool ms_lazy_pool(const NvnPoolHost *h)
{
    return h->cpu && o2n_commit_inside(&g_o2n_commit, pool_addr(h));
}

/* Fills in the listed pools and sorts all of them: the sample must know the
   others too, or their render targets and buffers would make the memory
   outside look far more zero than the reclaim finds it. */
static void ms_pools_find(MsSample *m)
{
    ms_pools_begin();
    m->n = 0;
    m->pages = m->zero = m->unread = 0;
    uint32_t s = 0;
    for (const NvnPoolHost *h; (h = next_pool(&s)) != NULL;) {
        if (!ms_lazy_pool(h)) {
            continue;
        }
        g_ms_pools.slot[g_ms_pools.n++] = s;
        if (m->n < MS_LISTED && h->size >= 1u << 20) {
            m->pool[m->n].slot = s;
            m->pool[m->n].lo = pool_addr(h);
            m->pool[m->n].hi = pool_addr(h) + h->size;
            m->pool[m->n].pages = m->pool[m->n].zero = 0;
            m->n++;
        }
    }
    ms_pools_sort();
}

/* Counts the all-zero pages in a sample of the mapped chunks. Returns false
   when it had to stop: the figures are partial then. */
static bool ms_sample(MsSample *m, const SampleGate *gate)
{
    const O2nCommit *c = &g_o2n_commit;
    const uint64_t chunk = 1ull << c->shift, pages = chunk / ZERO_SAMPLE_PAGE;
    const uint64_t chunks = __atomic_load_n(&c->limit, __ATOMIC_ACQUIRE) >> c->shift;
    for (uint64_t idx = 0; idx < chunks; idx += ZERO_SAMPLE_STRIDE) {
        const uint64_t a = c->base + (idx << c->shift);
        if (sample_must_stop(gate)) {
            return false;
        }
        /* Never a chunk compressed or with holes. While a map fills, one with
           pages missing looks as if it had none (commit.c
           o2n_commit_try_range). */
        const bool packed = c->zrec && __atomic_load_n(&c->zrec[idx], __ATOMIC_ACQUIRE);
        if (packed || __atomic_load_n(&c->filling, __ATOMIC_ACQUIRE) ||
            o2n_commit_has_holes(c, a) || !o2n_commit_mapped(c, a)) {
            continue;
        }
        uint32_t i = 0;
        while (i < m->n && !(a >= m->pool[i].lo && a < m->pool[i].hi)) {
            i++;
        }
        const bool in_pool = ms_in_pool(a), listed = i < m->n, outside = !listed && !in_pool;
        if (!ms_readable(a, chunk)) {
            m->unread += outside;
            continue;
        }
        const int32_t zero = o2n_commit_zero_pages(c, a, ZERO_SAMPLE_PAGE, o2n_safe_all_zero);
        if (zero < 0) {
            continue;
        }
        if (listed) {
            m->pool[i].pages += pages;
            m->pool[i].zero += (uint64_t)zero;
        }
        if (!outside) {
            continue;
        }
        m->pages += pages;
        m->zero += (uint64_t)zero;
        /* Tried on a safe copy. The chunk may have been dropped by now, and
           reading it directly would then make the supervisor fault and wait
           for memory that only it can free. */
        if (g_o2n_gfx.diagnostics && (uint64_t)zero < pages && chunk <= sizeof(g_own_buf) &&
            o2n_safe_copy(g_own_buf, (const void *)(uintptr_t)a, chunk) == 0) {
            trial_chunk(idx, g_own_buf, chunk);
        }
    }
    return true;
}

static void ms_listed_log(const MsSample *m, bool sampled)
{
    char name[40];
    bool shared = false;
    for (uint32_t i = 0; i < m->n; i++) {
        const uint32_t slot = m->pool[i].slot;
        const NvnPoolHost *h = &g_nvn.pools[slot - 1];
        const uint64_t mapped = o2n_commit_mapped_bytes(&g_o2n_commit, m->pool[i].lo,
                                                        m->pool[i].hi - m->pool[i].lo);
        char zero[32] = "";
        if (sampled) {
            snprintf(zero, sizeof(zero), " zero pages %lu%%,",
                     percent(m->pool[i].zero, m->pool[i].pages));
        }
        O2N_INFO("memory: pool %u (%lu MiB, flags 0x%x) has %lu MiB mapped and %lu MiB of GPU "
                 "windows,%s and gave %lu MiB back",
                 slot, IN_MIB(h->size), h->flags, IN_MIB(mapped), IN_MIB(h->part.win_bytes), zero,
                 IN_MIB(h->back.dropped));
        if (slot < NVN_CENSUS_POOLS) {
            snprintf(name, sizeof(name), "pool %u", slot);
            census_print(name, &g_nvn_census[slot]);
        } else {
            shared = true; /* one census for all of these: printed once */
        }
    }
    if (shared) {
        snprintf(name, sizeof(name), "pools %u and higher", NVN_CENSUS_POOLS);
        census_print(name, &g_nvn_census[0]);
    }
}

/* All pools in lazy memory (the listed ones can be a small part of it): their
   sum, how far the virtual ones are used, and the ones that hold most.
   Returns the bytes mapped in them. */
static uint64_t ms_all_pools_log(void)
{
    enum { MOST = 8 };
    struct {
        uint64_t mapped;
        uint32_t slot;
    } most[MOST];
    uint32_t nmost = 0, pools = 0, code = 0, s = 0;
    uint64_t mapped = 0, code_size = 0, code_mapped = 0, code_dropped = 0;
    for (const NvnPoolHost *h; (h = next_pool(&s)) != NULL;) {
        if (!ms_lazy_pool(h)) {
            continue;
        }
        const uint64_t m = o2n_commit_mapped_bytes(&g_o2n_commit, pool_addr(h), h->size);
        pools++;
        mapped += m;
        const bool shaders = h->flags & NVN_POOL_SHADER_CODE;
        if (shaders) {
            code_dropped += h->back.dropped;
            code_mapped += m;
            code_size += h->size;
            code++;
        }
        uint32_t i = nmost < MOST ? nmost++ : MOST;
        for (; i > 0 && most[i - 1].mapped < m; i--) {
            if (i < MOST) {
                most[i] = most[i - 1];
            }
        }
        if (i < MOST) {
            most[i].mapped = m;
            most[i].slot = s;
        }
    }
    O2N_INFO("memory: the %u pools together have %lu MiB mapped; %u are for shader code, %lu MiB "
             "in size, with %lu MiB mapped and %lu MiB given back",
             pools, IN_MIB(mapped), code, IN_MIB(code_size), IN_MIB(code_mapped), IN_MIB(code_dropped));
    /* What a virtual pool's textures and buffers reach is what its physical
       pool has to have mapped. */
    s = 0;
    for (const NvnPoolHost *h; (h = next_pool(&s)) != NULL;) {
        const uint64_t w0 = h->virt.asked[0], w1 = h->virt.asked[1];
        if ((h->flags & NVN_POOL_VIRTUAL) && (w0 | w1)) {
            O2N_INFO("memory: virtual pool %u (%lu MiB): the game used %u of the 128 windows of 2 "
                     "MiB it begins with (%016lx %016lx) and never asked for more than %lu KiB in "
                     "one go",
                     s, IN_MIB(h->size),
                     (unsigned)(__builtin_popcountll(w0) + __builtin_popcountll(w1)), UL(w0),
                     UL(w1), UL(h->virt.largest >> 10));
        }
    }
    for (uint32_t i = 0; i < nmost; i++) {
        const NvnPoolHost *h = &g_nvn.pools[most[i].slot - 1];
        char from[48];
        o2n_gate_describe(h->lr, from, sizeof(from));
        O2N_INFO("memory: most mapped %u: %lu MiB in pool %u, made from %s (%lu MiB, flags 0x%x); "
                 "GPU windows %lu MiB, given back %lu MiB",
                 i + 1, IN_MIB(most[i].mapped), most[i].slot, from, IN_MIB(h->size), h->flags,
                 IN_MIB(h->part.win_bytes), IN_MIB(h->back.dropped));
    }
    return mapped;
}

void o2n_nvn_mem_status(bool final)
{
    if (!__atomic_load_n(&g_o2n_commit.limit, __ATOMIC_ACQUIRE)) {
        /* No lazy memory: nothing to count pages in. */
        top_log();
        own_census(final);
        return;
    }
    MsSample m;
    ms_pools_find(&m);
    const SampleGate gate = sample_gate();
    const char *why_not = NULL;
    if (!o2n_commit_safe_reads()) {
        why_not = "in the test at boot, the safe reads failed";
    } else if (!final && !g_o2n_gfx.diagnostics) {
        why_not = "Diagnostics off";
    } else if (sample_thread_waits() || (!final && gate.waited)) {
        why_not = "a game thread waited for memory";
    } else if (!final && gate.low) {
        why_not = "under 128 MiB free (O2N_RPACE_LOW)";
    } else {
        const char *step = g_o2n_step;
        g_o2n_step = "status: zero-page sample"; /* the heartbeat shows it */
        if (!ms_sample(&m, &gate)) {
            why_not = "ended early: a thread of the game was held up for want of memory";
        }
        g_o2n_step = step;
    }
    ms_listed_log(&m, !why_not);
    if (g_discard_pool) {
        O2N_INFO("memory: pool %u discarded %lu textures (%lu MiB; nvn_discard_pool)",
                 g_discard_pool, UL(g_discarded), IN_MIB(g_discarded_bytes));
    }
    top_log();
    const uint64_t pooled = ms_all_pools_log(), all = o2n_commit_bytes(&g_o2n_commit);
    const uint64_t outside = all > pooled ? all - pooled : 0;
    if (why_not) {
        O2N_INFO("memory: %lu MiB are mapped outside the pools (no count of zero pages: %s)%s",
                 IN_MIB(outside), why_not, final ? "; final" : "");
        trial_clear(); /* a sample that stopped left partial figures */
    } else {
        O2N_INFO("memory: %lu MiB are mapped outside the pools, %lu%% of it zero pages, going by 1 "
                 "chunk in %u (%lu more could not be read)%s",
                 IN_MIB(outside), percent(m.zero, m.pages), ZERO_SAMPLE_STRIDE, UL(m.unread),
                 final ? "; final" : "");
    }
    trial_log();
}