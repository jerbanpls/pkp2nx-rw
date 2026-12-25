/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/*
 * Memory reclaim: when the process runs short, memory that costs the game
 * nothing goes back to the kernel. A pass has up to three steps, cheapest
 * first: pages that read all zero, the data finalized NVN pools left behind,
 * and chunks RAM compression can squeeze. What is given back is mapped again
 * by the exception entry (commit_asm.s) at the next touch.
 *
 * Candidates are looked for while the game runs. Each is checked again with
 * the game's threads paused, because it may have been written, put in a pool
 * or handed to an SVC since. Runtime threads only; a game thread cannot pause
 * itself.
 */

#include <switch.h>

#include <malloc.h>
#include <stdlib.h>
#include <string.h>

#include "commit_priv.h"
#include "o2n/boot.h"
#include "o2n/budget.h"
#include "o2n/commit.h"
#include "o2n/commit_boot.h"
#include "o2n/crash.h"
#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/giveback.h"
#include "o2n/heapalias.h"
#include "o2n/loader.h"
#include "o2n/log.h"
#include "o2n/reclaim.h"
#include "o2n/rpace.h"
#include "o2n/util.h"
#include "o2n/zram.h"

#define MIB(n) ((uint64_t)(n) << 20)
#define MS(n) ((uint64_t)(n) * 1000000ull)
#define US(n) ((uint64_t)(n) * 1000ull)

/* Passes run below this much free memory. The graphics service keeps 128 MiB
   free for the game's heap when it maps GPU memory (map_headroom), so this
   leaves room for GPU memory on top. */
#define PASS_BELOW O2N_RPACE_BELOW
#define PASS_MOST MIB(512)
#define PASS_EXTRA MIB(64)      /* a normal pass aims this far above PASS_BELOW */
#define PASS_EXTRA_OOM MIB(128) /* and one for a failed map this far */
#define NOW_EVERY_NS MS(250)
/* Every run the kernel unmaps splits its memory blocks, and those come from
   the title's system resource: short runs are left, and a pass ends while
   some of the resource is still free. */
#define RUN_MIN_PAGES 4
#define RESOURCE_SPARE MIB(8)
/* Passes for a failed map: a thread that still fails asks again within 5 ms
   and the supervisor looks every 2 ms, but each pass pauses the game. */
#define OOM_GAP_NS MS(20)
#define OOM_EMPTY_GAP_NS MS(100)
/* A scan of the supervisor's reads up to 1 GiB. At its own priority (24) on
   core 0 the game's main thread (44, pinned to that core) would wait for all
   of it, so it scans below every game thread, on any application core. */
#define SCAN_PRIORITY 0x3B
#define SCAN_CORES 0x7
#define SCAN_CHUNKS 16384 /* of 64 KiB; the next scan goes on from there */
#define MAX_RUNS 16384

/* How a pass interrupts the game: the longest pause and the least time
   between two. Long pauses close together would put several into one frame. */
typedef struct {
    uint64_t pause_ns, gap_ns;
} Tempo;

/* A thread waits for memory: get it soon. */
static const Tempo k_urgent = {MS(8), MS(2)};
/* The supervisor's own pass: at most one pause a frame. */
static const Tempo k_background = {MS(4), MS(25)};
/* The same with O2N_RPACE_LIGHT or more free. A longer pause in nearly every
   frame would keep a game with frame-rate control at its lower rate. */
static const Tempo k_light = {US(1500), MS(45)};

typedef struct {
    uint64_t addr, size;
} Run;

/* Ranges that a walk of somebody else's reports one by one, in room set aside
   at build time: while the game stands still nothing may be allocated. */
typedef struct {
    Run *const at;
    const uint32_t room;
    uint32_t n;
    bool over;      /* one did not fit any more */
    uint64_t bytes; /* the sum of those that did */
} RunList;

/* What became of the runs of one kind, by O2nReclaimResult. */
typedef struct {
    uint64_t n[O2N_RECLAIM_FAILED + 1];
    uint64_t passed_over; /* in a pool or named by an SVC */
} Tally;

static bool g_ready; /* set up, and the self-test on the heap passed */
/* 1 while a pass runs, and while somebody has the game paused. A pass takes the
   second one for each of its pauses. */
static uint32_t g_passing, g_pausing;
static uint64_t g_urgent_below;
static O2nRpace g_pace; /* of the supervisor's current pass */

/* A pass that was asked for in one way: when, and what it found. */
typedef struct {
    u64 at;
    uint64_t got;
} LastPass;
static LastPass g_by_tick, g_for_map; /* the supervisor's; those of them for a failed map */
static u64 g_by_service;

/* What other threads may ask for at any time (o2n_reclaim_count). */
static uint64_t g_count[O2N_RECLAIM_COUNTS];

/* The status lines' figures: the thread that has g_passing writes them. */
static struct {
    uint64_t passes, bytes, refused;
    uint64_t light, for_oom, yielded;
    uint64_t pause_ns_max;
    uint32_t pause_rc; /* why a game thread could not be paused */
    Tally heap;
    Tally own;
    uint64_t own_bytes, own_refused;
    Tally kept;
    uint64_t kept_bytes, kept_refused, kept_locked, kept_reused, kept_reused_left;
    uint64_t squeeze_rounds, squeeze_ns; /* background rounds and their work */
} g_stat;

static bool claim(uint32_t *flag)
{
    return __atomic_exchange_n(flag, 1, __ATOMIC_ACQUIRE) == 0;
}

static void let_go(uint32_t *flag)
{
    __atomic_store_n(flag, 0, __ATOMIC_RELEASE);
}

/* Only one thread at a time pauses the game: a pass, or another part of the
   runtime. Whoever waits looks again each millisecond. */
void o2n_pause_lock(void)
{
    while (!claim(&g_pausing)) {
        svcSleepThread((s64)MS(1));
    }
}

void o2n_pause_unlock(void)
{
    let_go(&g_pausing);
}

uint64_t o2n_reclaim_count(O2nReclaimCount which)
{
    return __atomic_load_n(&g_count[which], __ATOMIC_RELAXED);
}

static void count(O2nReclaimCount which, uint64_t more)
{
    __atomic_add_fetch(&g_count[which], more, __ATOMIC_RELAXED);
}

static uint64_t since_ns(u64 tick)
{
    return armTicksToNs(armGetSystemTick() - tick);
}

/* What the process can still get: memory, and the kernel's room to note it. */
typedef enum { MEMORY, RESOURCE } Stock;

static uint64_t left_of(Stock stock)
{
    static const struct {
        InfoType all, used;
    } k_ask[] = {
        [MEMORY] = {InfoType_TotalMemorySize, InfoType_UsedMemorySize},
        [RESOURCE] = {InfoType_SystemResourceSizeTotal, InfoType_SystemResourceSizeUsed},
    };
    /* What is used comes first: memory that another thread maps between the
       two calls must not look free. */
    const uint64_t used = o2n_mem_info(k_ask[stock].used), all = o2n_mem_info(k_ask[stock].all);
    const uint64_t left = used < all ? all - used : 0;
    return stock == MEMORY ? o2n_budget_left(o2n_budget_most(), used, left) : left;
}

/* Whether `gap` ns are over since something was done; 0: it never was. */
static bool due(u64 done, u64 now, uint64_t gap)
{
    return !done || armTicksToNs(now - done) >= gap;
}

/* ---- Lists of ranges ---- */

static void list_empty(RunList *l)
{
    l->n = 0;
    l->over = false;
    l->bytes = 0;
}

/* The callback of every walk that fills one: ctx is the list. */
static void list_add(void *ctx, uint64_t addr, uint64_t size)
{
    RunList *l = ctx;
    l->over |= l->n == l->room;
    if (!l->over) {
        l->at[l->n++] = (Run){addr, size};
        l->bytes += size;
    }
}

static int by_addr(const void *a, const void *b)
{
    const Run *x = a, *y = b;
    return (x->addr > y->addr) - (x->addr < y->addr);
}

/* In order of address, with those that touch or overlap made one. */
static void list_merge(RunList *l)
{
    qsort(l->at, l->n, sizeof(Run), by_addr);
    uint32_t kept = 0;
    uint64_t end = 0; /* of the last one kept */
    for (const Run *r = l->at; r < l->at + l->n; r++) {
        const uint64_t r_end = r->addr + r->size;
        if (!kept || r->addr > end) {
            l->at[kept++] = *r;
            end = r_end;
        } else if (r_end > end) {
            l->at[kept - 1].size += r_end - end;
            end = r_end;
        }
    }
    l->n = kept;
}

/* ---- Heap chunks that must stay: one bit each ---- */

static uint64_t *g_keep;
static size_t g_keep_words;

static uint64_t chunk_index(uint64_t addr)
{
    return (addr - g_o2n_commit.base) >> g_o2n_commit.shift;
}

static bool must_keep(uint64_t addr)
{
    uint64_t i = chunk_index(addr);
    return g_keep[i >> 6] >> (i & 63) & 1;
}

static void keep_range(void *ctx, uint64_t addr, uint64_t size)
{
    (void)ctx;
    const O2nCommit *c = &g_o2n_commit;
    const uint64_t top = c->base + c->limit, end = addr + size;
    if (!size || end < addr || addr >= top || end <= c->base) {
        return;
    }
    uint64_t i = addr > c->base ? chunk_index(addr) : 0;
    const uint64_t last = chunk_index((end < top ? end : top) - 1);
    for (; i <= last; i++) {
        g_keep[i >> 6] |= 1ull << (i & 63);
    }
}

/* Anew from what NVN holds: every pool, or only those the GPU may read. */
static void keep_refresh(void (*spans)(void (*)(void *, uint64_t, uint64_t), void *))
{
    memset(g_keep, 0, g_keep_words * sizeof(*g_keep));
    spans(keep_range, NULL);
}

/* The runs of zero pages the last scan found. */
static Run g_run_room[MAX_RUNS];
static RunList g_runs = {.at = g_run_room, .room = MAX_RUNS};

/* ---- Scan of the lazy heap ---- */

static uint64_t g_heap_cursor; /* chunk index the next scan starts at */
/* The last scan, for the log: wanted is in bytes, the rest are counts. */
static struct {
    uint64_t want;
    uint64_t chunks, pooled;       /* read; in pools */
    uint64_t zero_pages, unread;   /* unread: no plain memory, or gone meanwhile */
    uint64_t queries;
} g_scan;

/* The memory block QueryMemory returned last. */
static struct {
    uint64_t lo, hi;
    bool readable;
} g_block;

static bool block_holds(uint64_t a, size_t n)
{
    return a >= g_block.lo && a + n <= g_block.hi;
}

/* Asks for the block at an address. An error leaves an empty one. */
static void block_ask(uint64_t a, size_t n)
{
    MemoryInfo mi = {0};
    u32 page;
    g_scan.queries++;
    if (R_FAILED(svcQueryMemory(&mi, &page, a))) {
        mi.addr = mi.size = 0;
    }
    /* MapPhysicalMemory's (0x05), or the heap inside the game's module. */
    const bool heap = mi.type == MemType_Heap ||
                      (mi.type == MemType_ModuleCodeMutable && o2n_heap_inside(a, n));
    g_block.lo = mi.addr;
    g_block.hi = mi.addr + mi.size;
    g_block.readable = heap && (mi.perm & Perm_R) && mi.attr == 0;
}

/* Has [a, a + n) in g_block, asking the kernel only if it is not there yet.
   False if it lies in no single block; none is remembered then. */
static bool block_at(uint64_t a, size_t n)
{
    if (!block_holds(a, n)) {
        block_ask(a, n);
    }
    if (!block_holds(a, n)) {
        g_block.lo = g_block.hi = 0;
        return false;
    }
    return true;
}

/* Only pages the kernel shows mapped, readable and not locked by an IPC
   request are read. A fault would wait for the user exception slot, and the
   game thread that waits for this very pass holds it for up to 2 s
   (commit_asm.s). The safe read covers a page locked after the query. */
static int scan_page(const void *p, size_t n)
{
    if (block_at((uint64_t)(uintptr_t)p, n) && g_block.readable) {
        return o2n_safe_all_zero(p, n);
    }
    g_scan.unread++;
    return 0;
}

/* The heap's part of a scan: until it has read or found enough. */
static void heap_scan(void)
{
    const O2nCommit *c = &g_o2n_commit;
    O2nCommitWalk walk = o2n_commit_walk(c, &g_heap_cursor);
    static const O2nZeroSearch search = {RUN_MIN_PAGES, scan_page, list_add, &g_runs};
    uint64_t chunk;
    while (g_scan.chunks < SCAN_CHUNKS && g_runs.n < g_runs.room && g_runs.bytes < g_scan.want &&
           o2n_commit_walk_next(&walk, &chunk)) {
        if (must_keep(chunk)) {
            g_scan.pooled++;
            continue;
        }
        const int32_t pages = o2n_commit_zero_runs(c, chunk, &search);
        g_scan.zero_pages += pages > 0 ? (uint32_t)pages : 0;
        g_scan.chunks++;
    }
}

/* ---- Scan of the game's own mappings ----
   What the game maps itself with MapPhysicalMemory, in the alias region below
   the runtime's side range (o2n/gate.h lazy_side). The scan reads its whole
   64 KiB chunks outside the pools. They become runs only once the self-test
   allows it; until then they are counted, which says what it would gain. */

#define OWN_CHUNK O2N_GB_CHUNK
#define OWN_RUN_MOST (16 * OWN_CHUNK) /* a run is read again with the game paused */
#define MAX_SPANS O2N_NVN_MAX_POOLS

static Run g_pool_room[MAX_SPANS];
static RunList g_pools = {.at = g_pool_room, .room = MAX_SPANS}; /* sorted and merged */

/* Where the game may map something itself, whole chunks; hi 0: nowhere. */
typedef struct {
    uint64_t lo, hi;
} Area;

static struct {
    Area area;
    uint64_t cursor; /* the next scan goes on there */
    bool on;         /* its zero chunks may be given back; else they are counted */
} g_own;

/* The last scan of it: bytes by what they were, and its memory queries. */
typedef struct {
    uint64_t read, zero, unread; /* of those read: all zero; gone meanwhile */
    uint64_t pooled, out;        /* not read */
    uint64_t queries;
    bool too_many_pools; /* for the list: nothing was read */
} OwnScan;
static OwnScan g_own_scan;

/* The alias region up to what the runtime put at its top. */
static Area own_area(void)
{
    const O2nGateConfig *g = &g_o2n_gate;
    const uint64_t region = o2n_mem_info(InfoType_AliasRegionAddress);
    const uint64_t size = region ? o2n_mem_info(InfoType_AliasRegionSize) : 0;
    const uint64_t ours = g->lazy_side ? g->lazy_side : g->lazy_b;
    const uint64_t top = g->lazy ? ours : region + size;
    const Area whole = {O2N_ALIGN_UP(region, OWN_CHUNK), top & ~(OWN_CHUNK - 1)};
    return size && whole.lo < whole.hi ? whole : (Area){0, 0};
}

/* False when there are more pools than the list holds. */
static bool pools_refresh(void)
{
    list_empty(&g_pools);
    o2n_nvn_pool_spans(list_add, &g_pools);
    if (!g_pools.over) {
        list_merge(&g_pools);
    }
    return !g_pools.over;
}

static bool in_a_pool(uint64_t addr, uint64_t size)
{
    /* The first span that ends behind addr. */
    uint32_t i = 0;
    for (uint32_t n = g_pools.n; n;) {
        const uint32_t half = n / 2;
        const Run *s = &g_pools.at[i + half];
        if (s->addr + s->size <= addr) {
            i += half + 1;
            n -= half + 1;
        } else {
            n = half;
        }
    }
    return i < g_pools.n && g_pools.at[i].addr < addr + size;
}

/* 1: all zero, 0: not, -1: a page could not be read. In pages, as the game may
   unmap one while the others are read. */
static int own_zero(uint64_t at, uint64_t end)
{
    int zero;
    do {
        zero = o2n_safe_all_zero((const void *)(uintptr_t)at, O2N_COMMIT_PAGE);
        at += O2N_COMMIT_PAGE;
    } while (zero == 1 && at < end);
    return zero;
}

/* The run of zero chunks being collected. */
static Run g_open;

static void open_run_close(void)
{
    if (g_open.size && g_runs.bytes < g_scan.want) {
        list_add(&g_runs, g_open.addr, g_open.size);
    }
    g_open.size = 0;
}

static void open_run_grow(uint64_t chunk)
{
    if (!g_own.on) {
        return;
    }
    if (g_open.size == OWN_RUN_MOST || g_open.addr + g_open.size != chunk) {
        open_run_close();
    }
    if (!g_open.size) {
        g_open.addr = chunk;
    }
    g_open.size += OWN_CHUNK;
}

/* What a chunk counts as; NULL for RAM compression's store and its reserve. Only
   one that counts as read may be: reading one given back would map it again. */
static uint64_t *own_tally(uint64_t c)
{
    if (in_a_pool(c, OWN_CHUNK)) {
        return &g_own_scan.pooled;
    }
    if (!o2n_zram_in_store(c, OWN_CHUNK)) {
        return o2n_gb_is_out(&g_o2n_gb, c) ? &g_own_scan.out : &g_own_scan.read;
    }
    return NULL;
}

/* Counts one chunk; true if it is all zero and may go. */
static bool own_chunk(uint64_t c)
{
    uint64_t *const tally = own_tally(c);
    if (tally) {
        *tally += OWN_CHUNK;
    }
    if (tally != &g_own_scan.read) {
        return false;
    }
    const int zero = own_zero(c, c + OWN_CHUNK);
    if (zero) {
        *(zero > 0 ? &g_own_scan.zero : &g_own_scan.unread) += OWN_CHUNK;
    }
    return zero > 0;
}

/* What a pass may take a block of. shown: in the heap that the game sees. */
static bool block_is_plain(const MemoryInfo *mi, bool shown)
{
    const bool data = mi->type == MemType_Heap || (shown && mi->type == MemType_ModuleCodeMutable);
    return data && mi->perm == Perm_Rw && !mi->attr;
}

/* The whole chunks of [from, to), one memory block, as long as the budget lasts.
   Returns the first one not read. A run of zero chunks ends with its block. */
static uint64_t own_scan_block(uint64_t from, uint64_t to, uint32_t *budget)
{
    uint64_t c = O2N_ALIGN_UP(from, OWN_CHUNK);
    for (; *budget && c + OWN_CHUNK <= to; c += OWN_CHUNK, --*budget) {
        if (own_chunk(c)) {
            open_run_grow(c);
        } else {
            open_run_close();
        }
    }
    open_run_close();
    return c;
}

/* The same for the blocks of [from, to): only plain memory is read. */
static uint64_t own_scan_part(uint64_t from, uint64_t to, uint32_t *budget)
{
    O2nMemWalk map = {.at = from};
    while (*budget && map.at < to) {
        const uint64_t at = map.at;
        g_own_scan.queries++;
        if (!o2n_mem_next(&map)) {
            return to;
        }
        const uint64_t next = map.at < to ? map.at : to;
        if (block_is_plain(&map.block, false)) {
            const uint64_t c = own_scan_block(at, next, budget);
            if (c + OWN_CHUNK <= next) {
                return c; /* the budget ended here */
            }
        }
    }
    return map.at < to ? map.at : to;
}

/* The part of a scan that reads what the game maps itself: on from where the
   last one ended, and round to there if the budget lasts. */
static void own_scan(void)
{
    g_own_scan = (OwnScan){0};
    if (!g_own.area.hi) {
        return;
    }
    g_own_scan.too_many_pools = !pools_refresh();
    if (g_own_scan.too_many_pools) {
        return;
    }
    if (g_own.cursor < g_own.area.lo) {
        g_own.cursor = g_own.area.lo; /* the first scan */
    }
    const uint64_t start = g_own.cursor;
    uint32_t budget = SCAN_CHUNKS;
    g_open.size = 0;
    g_own.cursor = own_scan_part(start, g_own.area.hi, &budget);
    if (g_own.cursor == g_own.area.hi) {
        g_own.cursor = start > g_own.area.lo ? own_scan_part(g_own.area.lo, start, &budget) : g_own.area.lo;
    }
}

/* Finds runs of zero pages outside the pools, up to want bytes, while the
   game runs. Both parts go on from where the last scan stopped. */
static void scan(uint64_t want)
{
    g_scan = (typeof(g_scan)){.want = want};
    list_empty(&g_runs);
    g_block.lo = g_block.hi = 0; /* the memory map changed since */
    keep_refresh(o2n_nvn_pool_spans);
    heap_scan();
    own_scan();
}

/* ---- Kernel operations of a give-back ---- */

/* Every block of the range is plain read-write memory. More than one block is
   fine: a heap chunk of code-memory aliases stays split where holes were
   shown again. */
static bool op_plain(uint64_t addr, uint64_t size)
{
    const bool shown = o2n_heap_inside(addr, size);
    O2nMemWalk map = {.at = addr};
    while (map.at < addr + size) {
        if (!o2n_mem_next(&map) || !block_is_plain(&map.block, shown)) {
            return false;
        }
    }
    return true;
}

static uint32_t op_protect(uint64_t addr, uint64_t size, bool writable)
{
    return svcSetMemoryPermission((void *)(uintptr_t)addr, size, writable ? Perm_Rw : Perm_R);
}

/* Direct reads: op_plain saw the range mapped and nothing unmaps it now. The
   safe read would wait for the exception slot, which a paused game thread may
   hold. A cache line at a time, as the game stands still meanwhile. */
static int op_all_zero(const void *p, size_t n)
{
    const uint64_t *w = p, *end = w + n / 8;
    for (; end - w >= 8; w += 8) {
        if (w[0] | w[1] | w[2] | w[3] | w[4] | w[5] | w[6] | w[7]) {
            return 0;
        }
    }
    for (; w < end; w++) {
        if (*w) {
            return 0;
        }
    }
    return 1;
}

const O2nReclaimOps g_o2n_reclaim_ops = {
    .plain = op_plain,
    .protect = op_protect,
    .unmap = o2n_heap_unmap,
    .all_zero = op_all_zero,
};

/* ---- The game paused ---- */

/* The ranges SVCs in flight name, for memory outside the lazy heap. */
#define MAX_HELD 512
static Run g_held_room[MAX_HELD];
static RunList g_held = {.at = g_held_room, .room = MAX_HELD};

static void held_range(void *ctx, const O2nGateNamer *who, uint64_t addr, uint64_t size)
{
    keep_range(NULL, addr, size);
    if (g_own.on && size) {
        list_add(ctx, addr, size);
    }
}

static bool named_by_svc(uint64_t addr, uint64_t size)
{
    for (const Run *h = g_held.at; h < g_held.at + g_held.n; h++) {
        if (addr < h->addr + h->size && h->addr < addr + size) {
            return true;
        }
    }
    return false;
}

/* Room for those that end while the others are paused, too. */
#define MAX_LISTED (2 * O2N_GATE_MAX_THREADS)
typedef struct {
    uint32_t n;
    uint32_t handle[MAX_LISTED];
    bool paused[MAX_LISTED];
} Threads;

/* The kernel's id of the calling thread. */
static u64 my_id(void)
{
    u64 id = 0;
    svcGetThreadId(&id, CUR_THREAD_HANDLE);
    return id;
}

/* Pauses thread i. True if it cannot run now: paused, or it has ended. With
   *unstarted set the kernel refused because it was not started yet. */
static bool pause_one(Threads *t, uint32_t i, bool *unstarted)
{
    const Result rc = svcSetThreadActivity(t->handle[i], ThreadActivity_Paused);
    t->paused[i] = R_SUCCEEDED(rc);
    *unstarted = false;
    if (t->paused[i] || rc == KERNELRESULT(InvalidHandle)) {
        return true; /* a closed handle: the thread is gone */
    }
    *unstarted = rc == KERNELRESULT(InvalidState);
    g_stat.pause_rc = rc;
    return false;
}

/* Lists the game's threads that are not in there yet: how many. */
static uint32_t list_threads(Threads *t)
{
    uint32_t now[O2N_GATE_MAX_THREADS];
    const uint32_t n = o2n_gate_threads(now, O2N_GATE_MAX_THREADS), had = t->n;
    for (uint32_t k = 0; k < n && t->n < MAX_LISTED; k++) {
        uint32_t i = 0;
        while (i < had && t->handle[i] != now[k]) {
            i++;
        }
        if (i == had) {
            t->handle[t->n++] = now[k];
        }
    }
    return t->n - had;
}

/* False if a game thread may still run. One that is not paused yet may start
   another, so the list is read again until nothing is new. */
static bool pause_game(Threads *t)
{
    uint32_t later[MAX_LISTED], nlater = 0;
    const uint32_t rc0 = g_stat.pause_rc;
    uint32_t bad = 0;
    bool unstarted;
    const u64 self = my_id();
    t->n = 0;
    for (uint32_t i = 0; i < t->n || list_threads(t); i++) {
        u64 tid = 0;
        t->paused[i] = false;
        if (R_SUCCEEDED(svcGetThreadId(&tid, t->handle[i])) && tid == self) {
            bad = 0xffffffff; /* a game thread cannot pause the game */
            continue;
        }
        if (pause_one(t, i, &unstarted)) {
            continue;
        }
        /* An ended thread refuses too, but its handle is signalled. */
        s32 which;
        if (R_SUCCEEDED(svcWaitSynchronization(&which, &t->handle[i], 1, 0))) {
            continue;
        }
        if (unstarted) {
            later[nlater++] = i;
        } else {
            bad = g_stat.pause_rc;
        }
    }
    /* With the others paused nothing starts a waiting thread any more; one
       started just before is paused here. One that is never started must not
       stop every pass. */
    for (uint32_t k = 0; !bad && k < nlater; k++) {
        if (!pause_one(t, later[k], &unstarted) && !unstarted) {
            bad = g_stat.pause_rc;
        }
    }
    g_stat.pause_rc = bad ? bad : rc0;
    return !bad;
}

static void resume_game(const Threads *t)
{
    for (uint32_t i = 0; i < t->n; i++) {
        if (t->paused[i]) {
            svcSetThreadActivity(t->handle[i], ThreadActivity_Runnable);
        }
    }
}

typedef enum {
    GIVE_ZERO,        /* g_runs */
    GIVE_KEPT,        /* the data finalized pools left */
    GIVE_KEPT_REUSED, /* the same, runs the game made a pool over again too */
    GIVE_COPIES,      /* chunks with a packed copy (g_batch) */
} What;

/* A pass's progress; next is the item the next pause goes on with. */
typedef struct {
    What what;
    uint32_t next;
    uint64_t want, got;
    Tempo tempo;
    bool left;      /* GIVE_KEPT*: items are left to try */
    bool list_busy; /* GIVE_KEPT*: the list was locked, nothing tried */
    u64 since;      /* start of the current pause */
} Job;

static bool time_up(const Job *j)
{
    return since_ns(j->since) >= j->tempo.pause_ns;
}

static O2nReclaimResult give_run(const Run *r, bool heap)
{
    return heap ? o2n_commit_reclaim(&g_o2n_commit, r->addr, r->size, &g_o2n_reclaim_ops)
                : o2n_gb_reclaim(&g_o2n_gb, r->addr, r->size);
}

/* Whether somebody has a use for a run by now: a pool, a call in flight, or RAM
   compression with its store. */
static bool in_use(const Run *r, bool heap)
{
    if (heap) {
        return must_keep(r->addr); /* pools and calls are in there */
    }
    return in_a_pool(r->addr, r->size) || named_by_svc(r->addr, r->size) ||
           o2n_zram_in_store(r->addr, r->size);
}

/* own_ok: what is needed to judge the game's own memory is known. */
static void give_zero_runs(Job *j, bool own_ok)
{
    while (j->next < g_runs.n && j->got < j->want) {
        const Run *r = &g_runs.at[j->next++];
        const bool heap = o2n_commit_inside(&g_o2n_commit, r->addr);
        Tally *t = heap ? &g_stat.heap : &g_stat.own;
        if (!heap && !own_ok) {
            g_stat.own_refused++;
            continue;
        }
        if (in_use(r, heap)) {
            t->passed_over++;
            continue;
        }
        const O2nReclaimResult res = give_run(r, heap);
        t->n[res]++;
        if (res == O2N_RECLAIM_DONE) {
            j->got += r->size;
            g_stat.own_bytes += heap ? 0 : r->size;
        }
        if (time_up(j)) {
            return;
        }
    }
}

/* The data finalized pools left (o2n/giveback.h), oldest first. A pool the
   game makes over it again would read zero, so runs that happened to before
   go only with GIVE_KEPT_REUSED. A run whose bytes changed or that is no plain
   memory any more is in use again and forgotten; the others stay noted. */
static void give_kept(Job *j)
{
    O2nGbKeep *k = &g_o2n_gb_keep;
    j->left = j->list_busy = false;
    if (!o2n_nvn_kept_trylock()) {
        g_stat.kept_locked++;
        j->left = j->list_busy = true; /* the service thread notes a pool */
        return;
    }
    const uint64_t before = g_stat.kept_bytes;
    while (j->next < k->n && j->got < j->want) {
        const O2nGbKept e = k->e[j->next];
        if (in_a_pool(e.addr, e.size) || named_by_svc(e.addr, e.size)) {
            g_stat.kept.passed_over++;
            j->next++;
            continue;
        }
        const bool reused = o2n_gb_kept_reused(k, e.addr, e.size);
        if (reused && j->what != GIVE_KEPT_REUSED) {
            g_stat.kept_reused_left++;
            j->next++;
            continue;
        }
        const O2nReclaimResult res = o2n_gb_reclaim_kept(k, &g_o2n_gb, &e);
        g_stat.kept.n[res]++;
        if (res == O2N_RECLAIM_DONE) {
            j->got += e.size;
            g_stat.kept_bytes += e.size;
            g_stat.kept_reused += reused;
        }
        if (res == O2N_RECLAIM_FAILED) {
            j->next++;
        } else {
            o2n_gb_keep_remove(k, j->next); /* the next one moves here */
        }
        if (time_up(j)) {
            j->left = j->next < k->n && j->got < j->want;
            break;
        }
    }
    o2n_nvn_kept_unlock(g_stat.kept_bytes - before);
}

/* The chunks that RAM compression works on now. */
#define BATCH 32
#define URGENT_ROUNDS 32
static struct {
    O2nZramPick at[BATCH];
    uint32_t n;
} g_batch;

static void give_copies(Job *j)
{
    while (j->next < g_batch.n) {
        O2nZramPick *pick = &g_batch.at[j->next++];
        if (must_keep(pick->addr)) {
            o2n_zram_drop_copy(pick);
        } else {
            j->got += o2n_zram_give(pick);
        }
        if (time_up(j)) {
            return;
        }
    }
}

/* One pause: the game stopped, the job carried on until its time is up.
   False if the game could not be stopped safely; the pass ends then. */
static bool pause_and_give(Job *j)
{
    Threads t;
    g_o2n_reclaim_step = "the pause lock";
    o2n_pause_lock();
    g_o2n_reclaim_step = "pausing the game's threads";
    j->since = armGetSystemTick();
    bool ok = pause_game(&t);
    g_o2n_reclaim_step = "giving back, the game paused";
    if (ok) {
        keep_refresh(o2n_nvn_pool_spans);
        list_empty(&g_held);
        ok = o2n_gate_inflight(held_range, &g_held);
        g_stat.refused += !ok;
    }
    if (ok) {
        const bool own_ok = g_own.on && !g_held.over && pools_refresh();
        g_count[O2N_RECLAIM_PAUSES]++; /* only written here */
        if (j->what == GIVE_ZERO) {
            give_zero_runs(j, own_ok);
        } else if (j->what == GIVE_COPIES) {
            give_copies(j);
        } else if (own_ok) {
            give_kept(j);
        } else {
            g_stat.kept_refused++;
            j->left = j->list_busy = false;
        }
    }
    g_o2n_reclaim_step = "resuming the game's threads";
    resume_game(&t);
    const uint64_t took = since_ns(j->since);
    o2n_pause_unlock();
    g_o2n_reclaim_step = "between pauses";
    if (took > g_stat.pause_ns_max) {
        g_stat.pause_ns_max = took;
    }
    count(O2N_RECLAIM_PAUSE_NS, took);
    return ok;
}

/* ---- Work out of the game's way ---- */

/* 1 while the supervisor runs at SCAN_PRIORITY. The run watchdog (boot.c) sets
   2 when it got no CPU there and gives it its own priority back; from then on
   it keeps that. */
volatile uint32_t g_o2n_reclaim_low;

/* What the thread had before, if it was changed. */
typedef struct {
    bool spread;
    u64 cores;
    bool lowered;
    s32 prio;
} Quiet;

static bool low_flag(uint32_t from, uint32_t to)
{
    return __atomic_compare_exchange_n(&g_o2n_reclaim_low, &from, to, false, __ATOMIC_ACQ_REL,
                                       __ATOMIC_ACQUIRE);
}

static Quiet quiet_begin(void)
{
    Quiet q = {.prio = -1};
    s32 ideal = 0;
    const bool prio_known = R_SUCCEEDED(svcGetThreadPriority(&q.prio, CUR_THREAD_HANDLE));
    const bool cores_known = R_SUCCEEDED(svcGetThreadCoreMask(&ideal, &q.cores,
                                                              CUR_THREAD_HANDLE));
    /* The cores first (-3 keeps the ideal one): low on core 0 alone it can go
       without CPU for many seconds while the game loads. */
    q.spread = cores_known &&
               R_SUCCEEDED(svcSetThreadCoreMask(CUR_THREAD_HANDLE, -3, SCAN_CORES));
    q.lowered = prio_known && low_flag(0, 1);
    if (q.lowered && R_FAILED(svcSetThreadPriority(CUR_THREAD_HANDLE, SCAN_PRIORITY))) {
        __atomic_store_n(&g_o2n_reclaim_low, 0, __ATOMIC_RELEASE); /* whatever it holds by now */
        q.lowered = false;
    }
    return q;
}

static void quiet_end(const Quiet *q)
{
    if (q->spread) {
        svcSetThreadCoreMask(CUR_THREAD_HANDLE, -3, q->cores);
    }
    if (q->lowered) {
        svcSetThreadPriority(CUR_THREAD_HANDLE, (u32)q->prio);
        (void)low_flag(1, 0);
    }
}

static void scan_quiet(uint64_t want)
{
    static bool told;
    const Quiet q = quiet_begin();
    scan(want);
    quiet_end(&q);
    if (told) {
        return;
    }
    told = true;
    O2N_INFO("memory reclaim: background passes prescan at priority 0x%x on cores 0x%lx (%s, "
             "%s); one pause of the game lasts up to %lu us, %lu ms apart, with %lu MiB or more "
             "free, and up to %lu ms, %lu ms apart, below that; a pass that a thread waits for "
             "pauses it for longer and more often",
             SCAN_PRIORITY, LU(SCAN_CORES), q.lowered ? "priority set" : "priority unchanged",
             q.spread ? "cores set" : "cores unchanged", LU(k_light.pause_ns / 1000u),
             LU(k_light.gap_ns / MS(1)), LU(O2N_RPACE_LIGHT >> 20),
             LU(k_background.pause_ns / MS(1)), LU(k_background.gap_ns / MS(1)));
}

/* Announces a step before its first run. Only the launcher thread writes the
   log file, so there the line reaches the card at once. */
static void announce(bool *done, const char *what)
{
    if (*done) {
        return;
    }
    *done = true;
    const u64 self = my_id();
    O2N_INFO("memory reclaim: %s, on thread %lu (a log that ends here: it did not return)", what,
             LU(self));
    if (o2n_launcher_thread_is(self)) {
        o2n_logfile_pump();
    }
}

/* ---- RAM compression ---- */

/* A game thread waits after a failed map. A background pass ends for it: its
   pauses are far apart (a light pass runs about 20 s), the thread gives up
   after 2 s (O2N_COMMIT_OOM_TRIES), and only the supervisor's next tick can
   run the urgent pass. oom_want stays set for that. */
static bool must_yield(bool background)
{
    return background && __atomic_load_n(&g_o2n_commit.oom_want, __ATOMIC_ACQUIRE);
}

static uint64_t g_pick_cursor;

/* The next chunks to compress; false: there are none now. */
static bool pick_batch(O2nZramNeed need)
{
    O2nCommitWalk walk = o2n_commit_walk(&g_o2n_commit, &g_pick_cursor);
    uint64_t chunk;
    g_batch.n = 0;
    while (g_batch.n < BATCH && o2n_commit_walk_next(&walk, &chunk)) {
        if (!must_keep(chunk) && o2n_zram_may_pick(chunk)) {
            g_batch.at[g_batch.n++] = (O2nZramPick){.addr = chunk};
        }
    }
    o2n_zram_searched(need, g_batch.n < BATCH);
    return g_batch.n != 0;
}

static void announce_copies(void)
{
    static bool done;
    announce(&done, "first RAM compression copies");
}

static void announce_give(void)
{
    static bool done;
    announce(&done, "first compressed chunks given back");
}

/* Chunks that stayed untouched on probation: copied while the game runs, then
   given back. One that has no copy is shown to the game again. */
static void evict_cold(Job *j)
{
    O2nZramPick *const end = g_batch.at + g_batch.n;
    announce_copies();
    for (O2nZramPick *pick = g_batch.at; pick < end; pick++) {
        if (!must_yield(true) && o2n_zram_read_cold(pick)) {
            const Quiet q = quiet_begin();
            o2n_zram_pack_read(pick);
            quiet_end(&q);
        }
    }
    announce_give();
    for (O2nZramPick *pick = g_batch.at; pick < end; pick++) {
        j->got += o2n_zram_evict(pick);
    }
}

/* Chunks squeezed at once, for a thread that waits: each is given back before
   its copy's store pages are mapped, as there may be no memory for them yet. */
static void squeeze(Job *j, bool fresh)
{
    for (uint32_t i = 0; i < g_batch.n && (!fresh || j->got < j->want); i++) {
        j->got += o2n_zram_squeeze(g_batch.at[i].addr, fresh);
    }
}

/* With the heap as code-memory aliases (o2n/heapalias.h) no pause is needed:
   zram.c checks each chunk against the pools and the SVCs in flight itself.
   A background pass puts chunks on probation and gives back those left alone
   for g_pace.probe_ns; an urgent one takes all on probation, then fresh ones.
   One round; false when there is nothing more to do now. */
static bool alias_round(Job *j, bool background, O2nZramNeed need, uint32_t *probed)
{
    keep_refresh(o2n_nvn_gpu_spans);
    g_batch.n = o2n_zram_cold(g_batch.at, BATCH, background ? g_pace.probe_ns : 0);
    if (!background) {
        const bool fresh = !g_batch.n;
        if (fresh && !pick_batch(need)) {
            return false;
        }
        squeeze(j, fresh);
        return true;
    }
    if (g_batch.n) {
        evict_cold(j);
        return !must_yield(true);
    }
    const uint64_t waiting = (uint64_t)o2n_zram_probing() << g_o2n_commit.shift;
    if (waiting >= j->want - j->got || *probed >= g_pace.probe_step) {
        return false;
    }
    *probed += BATCH;
    if (!pick_batch(need)) {
        return false;
    }
    o2n_zram_probe(g_batch.at, g_batch.n);
    return true;
}

/* Without aliases: copies made while the game runs, given back in pauses. */
static bool paused_round(Job *j, bool background, O2nZramNeed need)
{
    if (!pick_batch(need)) {
        return false;
    }
    announce_copies();
    const Quiet q = background ? quiet_begin() : (Quiet){0};
    for (uint32_t i = 0; i < g_batch.n; i++) {
        if (!must_yield(background)) {
            o2n_zram_pack(&g_batch.at[i]);
        }
    }
    quiet_end(&q);
    announce_give();
    j->next = 0;
    while (j->next < g_batch.n) {
        if (must_yield(background) || !pause_and_give(j)) {
            for (; j->next < g_batch.n; j->next++) {
                o2n_zram_drop_copy(&g_batch.at[j->next]);
            }
            return false;
        }
        svcSleepThread((s64)j->tempo.gap_ns);
    }
    return true;
}

static void compress(Job *j, bool background, bool waiting)
{
    const O2nZramNeed need = waiting                              ? O2N_ZRAM_WAITED_FOR
                             : background && !g_pace.short_laps ? O2N_ZRAM_CALM
                                                                  : O2N_ZRAM_SHORT;
    const bool alias = o2n_heap_alias_on();
    /* A background pass that needs no pauses goes by the pace. */
    const bool paced = alias && background;
    const O2nRpaceRounds rounds =
        paced ? g_pace.squeeze : (O2nRpaceRounds){URGENT_ROUNDS, j->tempo.gap_ns};
    uint32_t probed = 0;
    j->what = GIVE_COPIES;
    for (uint32_t r = 0;
         r < rounds.most && j->got < j->want && left_of(RESOURCE) > RESOURCE_SPARE &&
         (!background || g_pace.ignore_hold || !o2n_zram_on_hold());
         r++) {
        g_stat.squeeze_rounds += paced;
        if (!alias) {
            if (!paused_round(j, background, need)) {
                return;
            }
            continue;
        }
        /* Copies in the reserve move to store pages of their own while memory
           allows, which makes room there for the next squeeze. */
        o2n_zram_reserve_tidy();
        if (!alias_round(j, background, need, &probed)) {
            return;
        }
        svcSleepThread((s64)rounds.gap_ns);
    }
}

/* ---- A pass ---- */

/* One pause; threads that wait after a failed map try again if it gave memory back. */
static bool give_and_wake(Job *j)
{
    const uint64_t before = j->got;
    const bool ok = pause_and_give(j);
    if (j->got != before) {
        o2n_commit_oom_freed();
    }
    return ok;
}

/* The runs the scan found. False if the pass must end. */
static bool zero_step(Job *j, bool background)
{
    j->what = GIVE_ZERO;
    j->next = 0;
    while (j->next < g_runs.n && j->got < j->want && left_of(RESOURCE) > RESOURCE_SPARE) {
        if (must_yield(background)) {
            g_stat.yielded++;
            return false;
        }
        if (!give_and_wake(j)) {
            return false;
        }
        svcSleepThread((s64)j->tempo.gap_ns);
    }
    return true;
}

static bool kept_step(Job *j, What what)
{
    uint32_t busy = 0;
    if (!__atomic_load_n(&g_o2n_gb_keep.n, __ATOMIC_RELAXED)) {
        return true; /* no pause for nothing */
    }
    j->what = what;
    j->next = 0;
    j->left = true;
    while (j->left && j->got < j->want && left_of(RESOURCE) > RESOURCE_SPARE) {
        if (!give_and_wake(j)) {
            return false;
        }
        busy += j->list_busy;
        if (busy > 8) {
            break;
        }
        if (j->left) {
            svcSleepThread((s64)j->tempo.gap_ns);
        }
    }
    return true;
}

/* What a pass is asked for. */
typedef struct {
    uint64_t want;   /* bytes */
    bool background; /* nobody waits for it */
    bool light;      /* with the shortest pauses; only in the background */
    bool failed;     /* a map failed: the game's, or the runtime's own of memory it
                        had given back */
    const char *who; /* for the log, after "pass" */
} Request;

/* How a pass went: when each of its parts was over, and what it had by then. */
enum { START, SCANNED, ZERO_DONE, KEPT_DONE, END, MARKS };
typedef struct {
    u64 at[MARKS];
    uint64_t got[MARKS];
} Course;

static void part_over(Course *c, int part, const Job *j)
{
    c->at[part] = armGetSystemTick();
    c->got[part] = j->got;
}

static uint64_t part_ms(const Course *c, int from, int to)
{
    return armTicksToNs(c->at[to] - c->at[from]) / MS(1);
}

static uint64_t part_mib(const Course *c, int from, int to)
{
    return (c->got[to] - c->got[from]) >> 20;
}

/* An urgent pass that took long gets a line with its parts. */
#define SLOW_PASS_MS 20u
#define SLOW_PASS_LINES 128u

/* Finds what the request wants, as far as it can: the bytes given back. */
static uint64_t pass(const Request *ask)
{
    static bool announced;
    static uint32_t slow_lines;
    if (!g_ready || !g_o2n_commit.enabled || !ask->want || !claim(&g_passing)) {
        return 0;
    }
    const bool background = ask->background;
    Job j = {.want = ask->want < PASS_MOST ? ask->want : PASS_MOST,
             .tempo = !background ? k_urgent : ask->light ? k_light : k_background};
    Course course;
    part_over(&course, START, &j);
    announce(&announced, "first pass starts");
    g_o2n_reclaim_step = "scanning";
    /* A quarter more than wanted: some runs are written before their turn. */
    const uint64_t look_for = j.want + j.want / 4;
    if (background) {
        scan_quiet(look_for);
        g_stat.light += ask->light;
    } else {
        scan(look_for);
        count(O2N_RECLAIM_URGENT, 1);
        count(O2N_RECLAIM_WAITED, ask->failed);
    }
    part_over(&course, SCANNED, &j);
    bool go_on = zero_step(&j, background);
    part_over(&course, ZERO_DONE, &j);
    /* The finalized pools' data goes after the zero pages, as the game may
       make a pool over it again, and only when memory must be found. The runs
       it did that with before go last, for a failed map only. */
    if (go_on && g_own.on && (!background || g_pace.ignore_hold)) {
        go_on = kept_step(&j, GIVE_KEPT) && (!ask->failed || kept_step(&j, GIVE_KEPT_REUSED));
    }
    part_over(&course, KEPT_DONE, &j);
    if (go_on && j.got < j.want && o2n_zram_mode() != O2N_ZRAM_OFF) {
        g_o2n_reclaim_step = "RAM compression";
        const uint64_t rounds = g_stat.squeeze_rounds;
        compress(&j, background, ask->failed);
        const uint64_t slept = (g_stat.squeeze_rounds - rounds) * g_pace.squeeze.gap_ns;
        const uint64_t took = since_ns(course.at[KEPT_DONE]);
        g_stat.squeeze_ns += took > slept ? took - slept : 0;
        g_stat.yielded += must_yield(background);
    }
    if (j.got) {
        o2n_commit_oom_freed();
    }
    g_stat.passes++;
    g_stat.bytes += j.got;
    g_o2n_reclaim_step = "none";
    part_over(&course, END, &j);
    /* From let_go on another thread's pass may write these. */
    const uint32_t runs = g_runs.n;
    const uint64_t queries = g_scan.queries, chunks = g_scan.chunks;
    let_go(&g_passing);
    const uint64_t ms = part_ms(&course, START, END);
    if (!background && ms >= SLOW_PASS_MS && slow_lines < SLOW_PASS_LINES) {
        slow_lines++;
        /* Scripts read this line: its words and their order stay. */
        O2N_INFO_LONG("memory reclaim: a pass %s took %lu ms: scan %lu ms (%lu heap chunks read, "
                      "%lu memory queries, %u runs found), zero pages %lu ms (%lu MiB), data of "
                      "finalized pools %lu ms (%lu MiB), RAM compression %lu ms (%lu MiB)%s",
                      ask->who, LU(ms), LU(part_ms(&course, START, SCANNED)), LU(chunks),
                      LU(queries), runs, LU(part_ms(&course, SCANNED, ZERO_DONE)),
                      LU(part_mib(&course, SCANNED, ZERO_DONE)),
                      LU(part_ms(&course, ZERO_DONE, KEPT_DONE)),
                      LU(part_mib(&course, ZERO_DONE, KEPT_DONE)),
                      LU(part_ms(&course, KEPT_DONE, END)), LU(part_mib(&course, KEPT_DONE, END)),
                      go_on ? "" : "; stopped early");
    }
    return j.got;
}

uint64_t o2n_reclaim_now(uint64_t want, bool failed)
{
    const u64 now = armGetSystemTick();
    if (!g_ready || !due(g_by_service, now, NOW_EVERY_NS)) {
        return 0;
    }
    g_by_service = now;
    return pass(&(Request){.want = want,
                           .failed = failed,
                           .who = "on the graphics service thread for a GPU map"});
}

bool o2n_reclaim_oom_ready(void)
{
    return due(g_for_map.at, armGetSystemTick(), g_for_map.got ? OOM_GAP_NS : OOM_EMPTY_GAP_NS);
}

void o2n_reclaim_set_urgent_below(uint32_t mib)
{
    g_urgent_below = MIB(mib);
}

/* ---- Figures ---- */

/* The least free memory seen at a tick, and the frames presented by then. */
typedef struct {
    uint64_t bytes;
    uint32_t frame;
} Low;

static Low g_low_line = {UINT64_MAX, 0}; /* since the last status line */
static Low g_low_run = {UINT64_MAX, 0};
static uint64_t g_malloc_most, g_malloc_told;

static void note_low(Low *low, uint64_t left, uint32_t frame)
{
    if (left < low->bytes) {
        *low = (Low){left, frame};
    }
}

/* newlib keeps no peak, so the runtime heap is looked at every 100 ms. */
static void sample_malloc(void)
{
    static u64 at;
    const u64 now = armGetSystemTick();
    if (!due(at, now, MS(100))) {
        return;
    }
    at = now;
    const uint64_t arena = (uint64_t)mallinfo().arena;
    if (arena > g_malloc_most) {
        g_malloc_most = arena;
    }
}

static void log_kept(void)
{
    const uint64_t *n = g_stat.kept.n;
    if (!(n[O2N_RECLAIM_DONE] | n[O2N_RECLAIM_NOT_ZERO] | n[O2N_RECLAIM_BUSY] |
          n[O2N_RECLAIM_FAILED] | g_stat.kept_refused | g_stat.kept_locked |
          g_stat.kept_reused_left)) {
        return;
    }
    O2N_INFO_LONG("memory reclaim: data finalized pools left: %lu MiB given back in all "
                  "(%lu runs, %lu of them made over again before, for a map that "
                  "failed; %lu passed over because a pool was made over them again; "
                  "%lu forgotten because their bytes changed, %lu because "
                  "they are no plain memory now, %lu failed unmaps, %lu passed over in "
                  "a live pool or named by an SVC, %lu batches that could not check "
                  "them, %lu that found the list busy)",
                  LU(g_stat.kept_bytes >> 20), LU(n[O2N_RECLAIM_DONE]), LU(g_stat.kept_reused),
                  LU(g_stat.kept_reused_left), LU(n[O2N_RECLAIM_NOT_ZERO]),
                  LU(n[O2N_RECLAIM_BUSY]), LU(n[O2N_RECLAIM_FAILED]), LU(g_stat.kept.passed_over),
                  LU(g_stat.kept_refused), LU(g_stat.kept_locked));
}

static void log_scan(void)
{
    O2N_INFO("memory reclaim: last scan read %lu chunks (%lu in NVN pools passed over; %lu pages "
             "not mapped or not readable, %lu memory queries): %lu MiB in all-zero pages, %lu "
             "MiB of them in %u runs of %u pages or more (wanted %lu MiB)",
             LU(g_scan.chunks), LU(g_scan.pooled), LU(g_scan.unread), LU(g_scan.queries),
             LU((g_scan.zero_pages * O2N_COMMIT_PAGE) >> 20), LU(g_runs.bytes >> 20), g_runs.n,
             RUN_MIN_PAGES, LU(g_scan.want >> 20));
    if (g_own_scan.too_many_pools) {
        O2N_INFO("memory reclaim: the game's own memory was not read (more than %u NVN pools)",
                 MAX_SPANS);
    } else if (g_own_scan.read || g_own_scan.pooled || g_own_scan.out) {
        O2N_INFO_LONG("memory reclaim: the game's own memory (MapPhysicalMemory): the last scan read "
                 "%lu MiB outside the NVN pools (%lu MiB in pools passed over, %lu MiB given "
                 "back already, %lu MiB not readable, %lu memory queries): %lu MiB in all-zero "
                 "64 KiB chunks (%s)",
                 LU(g_own_scan.read >> 20), LU(g_own_scan.pooled >> 20), LU(g_own_scan.out >> 20),
                 LU(g_own_scan.unread >> 20), LU(g_own_scan.queries), LU(g_own_scan.zero >> 20),
                 g_own.on ? "own-memory reclaims: given back" : "counted, not given back");
    }
    if (!g_own.on) {
        return;
    }
    const Tally *t = &g_stat.own;
    O2N_INFO_LONG("memory reclaim: own memory: %lu MiB of the game's own memory given back in all "
             "(%lu runs; %lu kept by the kernel, %lu written meanwhile, %lu failed unmaps, "
             "%lu in a pool or named by an SVC, %lu left out by a batch that could not list "
             "them); %lu chunks touched and mapped again so far (all give-backs)",
             LU(g_stat.own_bytes >> 20), LU(t->n[O2N_RECLAIM_DONE]), LU(t->n[O2N_RECLAIM_BUSY]),
             LU(t->n[O2N_RECLAIM_NOT_ZERO]), LU(t->n[O2N_RECLAIM_FAILED]), LU(t->passed_over),
             LU(g_stat.own_refused), LU(__atomic_load_n(&g_o2n_gb.faults, __ATOMIC_RELAXED)));
    log_kept();
}

/* Why the gate could not list the SVCs in flight: each reason once. */
static void log_refusal(void)
{
    static uint32_t told;
    const uint32_t why = o2n_gate_inflight_why() & ~told;
    told |= why;
    if (why & O2N_GATE_REFUSED_IPC) {
        O2N_INFO("memory reclaim: pass refused: the IPC message of a game thread's request in "
                 "flight is not readable");
    }
    if (why & O2N_GATE_REFUSED_THREADS) {
        O2N_ERR("memory reclaim: pass refused: the game has more threads than the runtime's list "
                "holds (%u); no pass runs from here on",
                O2N_GATE_MAX_THREADS);
    }
    if (why & O2N_GATE_REFUSED_NO_SLOT) {
        O2N_INFO("memory reclaim: pass refused: all %u in-flight slots were taken, and one more "
                 "game thread was in the gate",
                 O2N_GATE_MAX_THREADS);
    }
}

static void log_pass(uint64_t left, uint64_t got)
{
    const Tally *t = &g_stat.heap;
    O2N_INFO("memory reclaim: %lu MiB free, %lu MiB of zero pages given back (runs so far: %lu "
             "given back, %lu kept by the kernel, %lu written meanwhile, %lu failed, %lu named by "
             "SVCs; passes refused: %lu); longest pause %lu us",
             LU(left >> 20), LU(got >> 20), LU(t->n[O2N_RECLAIM_DONE]), LU(t->n[O2N_RECLAIM_BUSY]),
             LU(t->n[O2N_RECLAIM_NOT_ZERO]), LU(t->n[O2N_RECLAIM_FAILED]), LU(t->passed_over),
             LU(g_stat.refused), LU(g_stat.pause_ns_max / 1000));
    log_scan();
    if (g_stat.pause_rc) {
        O2N_INFO("memory reclaim: a game thread could not be paused (0x%x), so the pass ended there",
                 g_stat.pause_rc);
        g_stat.pause_rc = 0;
    }
}

/* ---- The supervisor's tick ---- */

/* Tells the threads that wait after a failed map that nothing is left. */
static void oom_nothing(void)
{
    __atomic_add_fetch(&g_o2n_commit.oom_empty, 1, __ATOMIC_RELEASE);
}

void o2n_reclaim_tick(void)
{
    sample_malloc();
    const uint64_t left = left_of(MEMORY);
    const uint32_t frame = __atomic_load_n(&g_o2n_gfx.frames, __ATOMIC_RELAXED);
    note_low(&g_low_line, left, frame);
    note_low(&g_low_run, left, frame);
    /* A map failed and a game thread waits: a pass now, whatever the free
       figure says, as the kernel's own limit is what failed. */
    const bool oom = __atomic_exchange_n(&g_o2n_commit.oom_want, 0, __ATOMIC_ACQ_REL) != 0;
    if (!g_ready || (left >= PASS_BELOW && !oom)) {
        /* A pass on another thread may be taking pages of the same store. */
        if (g_ready && o2n_heap_alias_on() && claim(&g_passing)) {
            o2n_zram_reserve_tidy();
            let_go(&g_passing);
        }
        if (oom) {
            oom_nothing();
        }
        return;
    }
    const u64 now = armGetSystemTick();
    g_pace = o2n_rpace(left, o2n_zram_probing(), g_by_tick.got);
    if (!oom && !due(g_by_tick.at, now, g_pace.every_ns)) {
        return;
    }
    g_by_tick.at = now;
    Request ask = {
        .want = (left < PASS_BELOW ? PASS_BELOW - left : 0) + (oom ? PASS_EXTRA_OOM : PASS_EXTRA),
        .background = !oom && left >= g_urgent_below, /* reclaim_urgent_below_mib */
        .failed = oom,
        .who = oom ? "of the supervisor for a failed map" : "of the supervisor",
    };
    ask.light = ask.background && g_pace.light;
    const uint64_t passes0 = g_stat.passes, refused0 = g_stat.refused;
    const uint32_t rc0 = g_stat.pause_rc; /* not logged yet; this pass's own goes first */
    g_stat.pause_rc = 0;
    const uint64_t got = pass(&ask);
    const bool cut = g_stat.pause_rc != 0, refused = g_stat.refused != refused0;
    if (!cut) {
        g_stat.pause_rc = rc0;
    }
    g_by_tick.got = got;
    if (refused) {
        log_refusal();
    }
    if (oom) {
        g_stat.for_oom++;
        g_for_map = (LastPass){now, got};
        /* The waiting thread asked again every 5 ms meanwhile. One that still
           fails asks once more; without this the next tick would run an urgent
           pass for a map that has succeeded by now. */
        __atomic_store_n(&g_o2n_commit.oom_want, 0, __ATOMIC_RELEASE);
        /* Only a whole pass, or none being possible, shows nothing is left. */
        const bool whole = g_stat.passes != passes0 && !refused && !cut;
        if (!got && (whole || !g_o2n_commit.enabled)) {
            oom_nothing();
        }
    }
    /* A pass that found little gets a line only at passes 1, 2, 4, 8, ... */
    if (got >= MIB(1) || !(g_stat.passes & (g_stat.passes - 1))) {
        log_pass(left, got);
    }
}

void o2n_reclaim_log_status(bool final)
{
    if (g_low_line.bytes != UINT64_MAX && (final || g_low_line.bytes < PASS_BELOW)) {
        O2N_INFO("memory: at the tightest %lu MiB were free since the last such line (frame %u), and "
                 "%lu MiB in the whole run (frame %u)",
                 LU(g_low_line.bytes >> 20), g_low_line.frame, LU(g_low_run.bytes >> 20),
                 g_low_run.frame);
    }
    g_low_line.bytes = UINT64_MAX;
    if (final || g_malloc_most > g_malloc_told) {
        g_malloc_told = g_malloc_most;
        O2N_INFO("memory: peak of the runtime's own heap: %lu KiB of its %lu MiB",
                 LU(g_malloc_most >> 10), LU(O2N_LAUNCHER_HEAP >> 20));
    }
    if (g_stat.passes == 0 || !g_ready) {
        return; /* no pass, nothing to say of them */
    }
    O2N_INFO("memory reclaim: %lu MiB given back in %lu passes (%lu light; paused the game %lu "
             "times, at most %lu us; %lu were for a failed map, %lu stopped for one); %lu MiB "
             "free, system resource %lu KiB left%s",
             LU(g_stat.bytes >> 20), LU(g_stat.passes), LU(g_stat.light),
             LU(g_count[O2N_RECLAIM_PAUSES]),
             LU(g_stat.pause_ns_max / 1000), LU(g_stat.for_oom), LU(g_stat.yielded),
             LU(left_of(MEMORY) >> 20), LU(left_of(RESOURCE) >> 10), final ? "; final" : "");
    if (g_stat.squeeze_rounds) {
        O2N_INFO("memory reclaim: RAM compression in the background: %lu rounds of %lu us each (mean); "
                 "passes that could not wait: %lu, %lu of them because the game was out of memory",
                 LU(g_stat.squeeze_rounds),
                 LU(g_stat.squeeze_ns / g_stat.squeeze_rounds / 1000),
                 LU(g_count[O2N_RECLAIM_URGENT]), LU(g_count[O2N_RECLAIM_WAITED]));
    }
    log_scan();
}

/* ---- Self-tests at boot ---- */

/* A page made read-only that another thread makes writable 5 ms later, and a
   write to it meanwhile: the exception entry must retry the write. */
typedef struct {
    void *page;
    uint32_t rc;
} Unlocker;

static void unlock_later(void *arg)
{
    Unlocker *u = arg;
    svcSleepThread((s64)MS(5));
    u->rc = svcSetMemoryPermission(u->page, O2N_COMMIT_PAGE, Perm_Rw);
}

/* The result of making it writable again, 0xffffffff if the test did not run. */
static uint32_t write_while_locked(volatile uint64_t *word, uint64_t value)
{
    Unlocker u = {(void *)(uintptr_t)word, 0xffffffff};
    Thread helper;
    Result rc = svcSetMemoryPermission(u.page, O2N_COMMIT_PAGE, Perm_R);
    if (R_SUCCEEDED(rc)) {
        rc = threadCreate(&helper, unlock_later, &u, NULL, 0x2000, 0x2c, -2);
    }
    if (R_FAILED(rc)) {
        return u.rc;
    }
    threadStart(&helper);
    *word = value; /* faults until the helper has run */
    threadWaitForExit(&helper);
    threadClose(&helper);
    return u.rc;
}

static uint32_t type_at(uint64_t addr)
{
    MemoryInfo mi = {0};
    u32 page;
    svcQueryMemory(&mi, &page, addr);
    return mi.type;
}

static volatile uint64_t *word_at(uint64_t addr)
{
    return (volatile uint64_t *)(uintptr_t)addr;
}

/* On the first two chunks of the heap range, before the game has any: part of
   a chunk and a whole chunk given back and touched again, and the locked page
   above. All of it is undone. A failure turns reclaims off; an exception entry
   that does not work stops the boot here, which the summary then says. */
static bool heap_self_test(O2nCommit *c)
{
    static const uint64_t mark = 0x0123456789abcdefull;
    enum { HOLE = 4, TOUCH = 5, WRITE = 6, LOCK = 8, SECOND = 12 }; /* pages */
    const uint64_t page = O2N_COMMIT_PAGE, chunk = 1ull << c->shift, base = c->base;
    const bool can = chunk >= (SECOND + 4) * page && !c->limit && c->enabled;
    if (!can) {
        O2N_INFO("memory reclaim self-test: not run: it needs chunks of 64 KiB or more and a heap "
                 "that is on and still empty (chunk 0x%lx, limit 0x%lx, on: %u)",
                 LU(chunk), LU(c->limit), c->enabled);
        return false;
    }
    o2n_summary_write("Stopped in the memory reclaim self-test at boot (a page it gave back was "
                      "touched, and that never ended). See last.log.");
    O2N_INFO("memory reclaim self-test: on 0x%lx (a log that ends here means that the exception "
             "entry does not map a reclaimed page again)",
             LU(base));
    o2n_logfile_pump(); /* on the card before the first touch */
    const uint64_t retries0 = c->repeats;
    O2nReclaimResult part = O2N_RECLAIM_BUSY, whole = O2N_RECLAIM_BUSY;
    uint32_t hole = 0xff, unlocked = 0xffffffff;
    uint64_t back = ~0ull; /* what given back memory reads; this one: it was not looked at */
    __atomic_store_n(&c->limit, 2 * chunk, __ATOMIC_RELEASE);
    bool ok = !o2n_commit_range(c, base, 2 * chunk);
    if (ok) {
        *word_at(base) = mark; /* so that the chunk is not all zero */
        part = o2n_commit_reclaim(c, base + HOLE * page, 4 * page, &g_o2n_reclaim_ops);
        hole = type_at(base + TOUCH * page);
        back = word_at(base + TOUCH * page)[1]; /* the entry maps the hole again */
        *word_at(base + WRITE * page) = 6;
        const O2nReclaimResult second = o2n_commit_reclaim(c, base + SECOND * page, 4 * page,
                                                           &g_o2n_reclaim_ops);
        whole = o2n_commit_reclaim(c, base + chunk, chunk, &g_o2n_reclaim_ops);
        back |= *word_at(base + chunk + 64);
        unlocked = write_while_locked(word_at(base + LOCK * page), 8);
        ok = part == O2N_RECLAIM_DONE && second == O2N_RECLAIM_DONE && whole == O2N_RECLAIM_DONE &&
             hole == MemType_Unmapped && !back && !unlocked &&
             *word_at(base + WRITE * page) == 6 && *word_at(base + LOCK * page) == 8 &&
             *word_at(base) == mark;
    }
    O2N_INFO("memory reclaim self-test: a chunk in part: %d, its state 0x%x, and its page read "
             "%s afterwards; a whole one: %d; a write during a pass: unlocked with 0x%x, "
             "%lu tries -> %s",
             part, hole, back ? "not zero" : "zero", whole, unlocked, LU(c->repeats - retries0),
             ok ? "ok" : "FAILED");
    __atomic_store_n(&c->limit, 0, __ATOMIC_RELEASE);
    (void)o2n_commit_release(c);
    return type_at(base) == MemType_Unmapped && ok;
}

/* The same for memory outside the lazy heap (o2n/giveback.h), on two chunks
   near the top of the side range: inside the give-back's range, below the NVN
   self-test's 4 MiB, and before any queue uses it. The counters are put back
   too. A failure leaves such memory counted only. */
static bool own_self_test(O2nGiveback *g)
{
    enum { MARK = 3, REWRITE = 4, TOUCH = 7 }; /* words */
    const uint64_t side = g_o2n_gate.lazy_side;
    const uint64_t a = side ? side + O2N_SIDE_SIZE - MIB(4) - 4 * OWN_CHUNK : 0;
    const uint64_t both = 2 * OWN_CHUNK;
    if (!a || !g->bits || a < g->base || a + both > g->base + g->size) {
        O2N_INFO("memory reclaim: own-memory self-test: no room for it (side range 0x%lx, "
                 "give-back range 0x%lx+0x%lx)",
                 LU(side), LU(g->base), LU(g->size));
        return false;
    }
    const uint32_t mapped = o2n_commit_svc_map(a, both);
    if (mapped) {
        O2N_INFO("memory reclaim: own-memory self-test: MapPhysicalMemory(0x%lx) -> 0x%x", LU(a),
                 mapped);
        return false;
    }
    const struct {
        uint64_t given, peak, taken, faults, reclaimed;
    } before = {g->given, g->peak, g->taken, g->faults, g->reclaimed};
    const uint64_t retries0 = g_o2n_commit.repeats;
    o2n_summary_write("Stopped in the own-memory self-test at boot (a chunk it gave back was "
                      "touched, and that never ended). See last.log.");
    O2N_INFO("memory reclaim: own-memory self-test on 0x%lx (a log that ends here means that the "
             "exception entry does not map a chunk given back again)",
             LU(a));
    o2n_logfile_pump(); /* on the card before the first touch */
    __atomic_store_n(&g->own, 1, __ATOMIC_RELEASE); /* the entry retries locked pages */
    volatile uint64_t *first = word_at(a), *second = word_at(a + OWN_CHUNK);
    second[MARK] = 0x5a5a5a5a;
    const O2nReclaimResult refused = o2n_gb_reclaim(g, a, both); /* not all zero */
    second[REWRITE] = 4; /* and writable again */
    const O2nReclaimResult gone = o2n_gb_reclaim(g, a, OWN_CHUNK);
    const uint32_t state = type_at(a);
    const bool marked = o2n_gb_is_out(g, a);
    const uint64_t back = first[TOUCH]; /* the entry maps it again */
    const bool cleared = !o2n_gb_is_out(g, a) && g->faults == before.faults + 1;
    volatile uint64_t *locked = word_at(a + 2 * O2N_COMMIT_PAGE);
    const uint32_t unlocked = write_while_locked(locked, 8);
    const bool ok = refused == O2N_RECLAIM_NOT_ZERO && gone == O2N_RECLAIM_DONE &&
                    state == MemType_Unmapped && marked && !back && cleared && !unlocked &&
                    *locked == 8 && second[MARK] == 0x5a5a5a5a && second[REWRITE] == 4;
    O2N_INFO("memory reclaim: own-memory self-test: one of two chunks not zero: %d, the zero one %d "
             "(state 0x%x, %s), touched again reads %s (%s); read-only page written (restore "
             "0x%x); %lu retries -> %s",
             refused, gone, state, marked ? "marked" : "not marked", back ? "not zero" : "zero",
             cleared ? "mark cleared" : "mark kept", unlocked,
             LU(g_o2n_commit.repeats - retries0), ok ? "ok" : "FAILED");
    const uint32_t unmapped = o2n_commit_svc_unmap(a, both);
    (void)o2n_gb_forget(g, a, both);
    g->given = before.given;
    g->peak = before.peak;
    g->taken = before.taken;
    g->faults = before.faults;
    g->reclaimed = before.reclaimed;
    const bool works = ok && !unmapped && type_at(a) == MemType_Unmapped;
    if (!works) {
        __atomic_store_n(&g->own, 0, __ATOMIC_RELEASE); /* the entry and all others: not ours */
        O2N_INFO("memory reclaim: own-memory self-test: its chunks unmapped at the end -> 0x%x "
                 "(state 0x%x)",
                 unmapped, type_at(a));
    }
    return works;
}

/* Passes may take the game's own mappings too, if the self-test says so. */
void o2n_reclaim_own(void)
{
    if (!g_own.area.hi || !g_ready) {
        O2N_INFO("memory reclaim: the memory the game maps itself is not given back (there is no "
                 "range for it, or reclaims are off)");
    } else if (!o2n_nvn_gb_ready()) {
        O2N_INFO("memory reclaim: what the game maps itself stays with it (the give-back does "
                 "not reach all of the alias region)");
    } else if (!own_self_test(&g_o2n_gb)) {
        O2N_ERR("memory reclaim: own-memory self-test failed: what the game maps itself is "
                "counted, never given back");
    } else {
        O2N_INFO("memory reclaim: own memory: all-zero 64 KiB chunks of what the game maps itself "
                 "(0x%lx..0x%lx), outside the NVN pools, are given back too, up to %lu KiB in one "
                 "run",
                 LU(g_own.area.lo), LU(g_own.area.hi), LU(OWN_RUN_MOST >> 10));
        g_own.on = true; /* from the next scan on */
    }
}

/* After the lazy heap is set up, before the game runs. Two bitmaps with a bit
   for each chunk, in one piece: which must stay, and which have holes. */
bool o2n_reclaim_init(void)
{
    O2nCommit *const heap = &g_o2n_commit;
    if (!heap->bitmap) { /* there is none, so nothing to give back */
        return false;
    }
    const size_t words = o2n_commit_bitmap_words(heap->cap, heap->shift);
    uint64_t *bits = calloc(2 * words, sizeof(*bits));
    if (!bits) {
        O2N_ERR("memory reclaim: off: the runtime heap has no room for %zu words of bitmaps", words);
        return false;
    }
    g_keep = bits;
    g_keep_words = words;
    g_own.area = own_area();
    o2n_commit_set_holes(heap, bits + words);
    g_ready = heap_self_test(heap);
    if (g_ready) {
        return true;
    }
    o2n_commit_set_holes(heap, NULL); /* before its memory goes */
    g_keep = NULL;
    g_keep_words = 0;
    free(bits);
    O2N_ERR("memory reclaim: off: its self-test failed (the line above says where)");
    return false;
}
