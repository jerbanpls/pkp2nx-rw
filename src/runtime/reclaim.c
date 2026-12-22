/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "o2n/boot.h"
#include "o2n/commit.h"
#include "o2n/commit_boot.h"
#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/giveback.h"
#include "o2n/heapalias.h"
#include "o2n/loader.h"
#include "o2n/log.h"
#include "o2n/reclaim.h"
#include "o2n/rpace.h"
#include "o2n/zlap.h"
#include "o2n/zram.h"

#define RECLAIM_BELOW (512ull << 20)
#define RECLAIM_MAX_PASS (512ull << 20)
#define RECLAIM_NOW_EVERY_NS (250ull * 1000000ull)
#define RECLAIM_MIN_PAGES 4u
#define RECLAIM_RESOURCE_SPARE (8ull << 20)
#define RECLAIM_PAUSE_NS (8ull * 1000000ull)
#define RECLAIM_GAP_NS (2ull * 1000000ull)
#define RECLAIM_BG_PAUSE_NS (4ull * 1000000ull)
#define RECLAIM_BG_GAP_NS (25ull * 1000000ull)
#define RECLAIM_LIGHT O2N_RPACE_LIGHT
#define RECLAIM_LIGHT_PAUSE_NS (1500ull * 1000ull)
#define RECLAIM_LIGHT_GAP_NS (45ull * 1000000ull)
#define RECLAIM_OOM_WANT (128ull << 20)
#define RECLAIM_OOM_EMPTY_GAP_NS 100000000ull
#define RECLAIM_OOM_GAP_NS 20000000ull
#define RECLAIM_SCAN_PRIORITY 0x3B
#define RECLAIM_SCAN_CORES 0x7u
#define RECLAIM_MAX_RUNS 16384u
#define RECLAIM_SCAN_CHUNKS 16384u
#define HEAP_SAMPLE_NS 100000000ull
#define OWN_CHUNK O2N_GB_CHUNK
#define OWN_PAGE 0x1000ull
#define OWN_MAX_SPANS O2N_NVN_MAX_POOLS
#define OWN_RUN_MAX (16u * OWN_CHUNK)
#define OWN_MAX_HELD 512u
#define ZRAM_BATCH 32u
#define ZRAM_ROUNDS 32u
#define PASS_SLOW_MS 20u
#define PASS_SLOW_LINES 128u

extern uint64_t g_o2n_launcher_tid;

volatile uint32_t g_o2n_reclaim_low;

typedef struct {
    uint64_t addr;
    uint64_t size;
} Run;

typedef struct {
    s32 prio;
    u64 mask;
    bool low;
    bool wide;
} LowPrio;

typedef struct {
    uint64_t addr;
    uint32_t rc;
} RestoreArg;

static Run g_runs[RECLAIM_MAX_RUNS];
static uint32_t g_nruns;
static uint64_t g_run_bytes;
static uint64_t *g_skip;
static size_t g_skip_words;
static uint64_t g_cursor;
static uint32_t g_busy;
static uint32_t g_pause_lock;
static bool g_ready;
static u64 g_last_pass;
static u64 g_last_now;
static uint64_t g_last_got;
static uint32_t g_refused_told;
static uint64_t g_low_win = UINT64_MAX;
static uint64_t g_low_run = UINT64_MAX;
static uint32_t g_low_win_frame;
static uint32_t g_low_run_frame;
static uint64_t g_heap_most;
static uint64_t g_heap_logged;
static u64 g_heap_sampled;

static struct {
    uint64_t passes, bytes, runs, busy, not_zero, failed, skipped, refused, pauses;
    uint64_t oom_passes, light_passes, urgent_passes, waited_passes;
    uint64_t zr_rounds, zr_work_ns;
    uint64_t yielded;
    uint64_t pause_ns_max, pause_ns_total;
    uint64_t last_bytes;
    uint32_t last_rc;
    bool bg_noted;
    uint64_t own_runs, own_busy, own_not_zero, own_failed, own_skipped, own_refused, own_bytes;
    uint64_t kept_runs, kept_bytes, kept_changed, kept_busy, kept_failed, kept_skipped, kept_refused, kept_locked;
    uint64_t kept_reused_runs, kept_reused_left;
} g_stat;

static struct {
    uint64_t want, chunks, pooled, zero_pages, unread, queries;
} g_scan;

static uint64_t g_block_lo;
static uint64_t g_block_hi;
static bool g_block_readable;

static Run g_spans[OWN_MAX_SPANS];
static uint32_t g_nspans;
static bool g_spans_full;
static bool g_own_on;
static uint64_t g_own_lo;
static uint64_t g_own_hi;
static uint64_t g_own_cursor;

static struct {
    uint64_t read, pooled, out, unread, zero, queries;
    bool too_many_pools;
} g_own;

static uint64_t g_own_run;
static uint64_t g_own_run_size;

static Run g_held_own[OWN_MAX_HELD];
static uint32_t g_nheld_own;
static bool g_held_full;

static uint64_t g_zc[ZRAM_BATCH];
static uint32_t g_zr[ZRAM_BATCH];
static uint32_t g_nzc;
static uint64_t g_zcursor;
static u64 g_zlap;

static O2nRpace g_pace;
static uint64_t g_urgent_below;
static bool g_mark_pass;
static bool g_mark_copy;
static bool g_mark_give;
static u64 g_oom_pass_at;
static uint64_t g_oom_pass_got;

static bool plain(uint64_t addr, uint64_t size);
static uint32_t protect(uint64_t addr, uint64_t size, bool writable);
static int plain_all_zero(const void *p, size_t n);

static const O2nReclaimOps k_ops = {plain, protect, o2n_heap_unmap, plain_all_zero};

void o2n_pause_lock(void) {
    while (__atomic_exchange_n(&g_pause_lock, 1u, __ATOMIC_ACQUIRE) != 0u)
        svcSleepThread(1000000);
}

void o2n_pause_unlock(void) {
    __atomic_store_n(&g_pause_lock, 0u, __ATOMIC_RELEASE);
}

const O2nReclaimOps *o2n_reclaim_ops(void) {
    return &k_ops;
}

static uint64_t free_bytes(void) {
    u64 used = 0, total = 0;
    if (R_FAILED(svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0)) ||
        R_FAILED(svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0)))
        return 0u;
    return total > used ? total - used : 0u;
}

static uint64_t resource_left(void) {
    u64 total = 0, used = 0;
    if (R_FAILED(svcGetInfo(&total, InfoType_SystemResourceSizeTotal, CUR_PROCESS_HANDLE, 0)) ||
        R_FAILED(svcGetInfo(&used, InfoType_SystemResourceSizeUsed, CUR_PROCESS_HANDLE, 0)))
        return 0u;
    return total > used ? total - used : 0u;
}

static uint64_t ms_between(u64 a, u64 b) {
    return armTicksToNs(b - a) / 1000000ull;
}

static void skip_range(void *ctx, uint64_t addr, uint64_t size) {
    (void)ctx;
    const O2nCommit *c = &g_o2n_commit;
    if (!size || addr + size < addr || !g_skip)
        return;
    uint64_t limit = __atomic_load_n(&c->limit, __ATOMIC_ACQUIRE);
    uint64_t rlo = c->base;
    uint64_t rhi = c->base + limit;
    uint64_t lo = addr > rlo ? addr : rlo;
    uint64_t hi = (addr + size) < rhi ? (addr + size) : rhi;
    if (hi <= lo)
        return;
    uint64_t c0 = (lo - c->base) >> c->shift;
    uint64_t c1 = (hi - 1u - c->base) >> c->shift;
    for (uint64_t i = c0; i <= c1; i++) {
        if (i / 64u < g_skip_words)
            g_skip[i / 64u] |= 1ull << (i % 64u);
    }
}

static bool skipped(uint64_t addr) {
    const O2nCommit *c = &g_o2n_commit;
    uint64_t i = (addr - c->base) >> c->shift;
    return (i / 64u < g_skip_words) && ((g_skip[i / 64u] & (1ull << (i % 64u))) != 0u);
}

static void add_run(void *ctx, uint64_t addr, uint64_t size) {
    (void)ctx;
    if (g_nruns >= RECLAIM_MAX_RUNS)
        return;
    g_runs[g_nruns].addr = addr;
    g_runs[g_nruns].size = size;
    g_nruns++;
    g_run_bytes += size;
}

static int scan_all_zero(const void *p, size_t n) {
    uint64_t a = (uint64_t)(uintptr_t)p;
    if (a < g_block_lo || a + n > g_block_hi) {
        MemoryInfo mi = {0};
        u32 pi = 0;
        g_scan.queries++;
        if (R_FAILED(svcQueryMemory(&mi, &pi, a))) {
            g_block_lo = g_block_hi = 0u;
            g_scan.unread++;
            return 0;
        }
        g_block_lo = mi.addr;
        g_block_hi = mi.addr + mi.size;
        g_block_readable = ((mi.type == 0x05u) ||
                            (mi.type == MemType_ModuleCodeMutable && o2n_heap_inside(a, n))) &&
                           (mi.perm & Perm_R) && mi.attr == 0u;
        if (a < g_block_lo || a + n > g_block_hi) {
            g_block_lo = g_block_hi = 0u;
            g_scan.unread++;
            return 0;
        }
    }
    if (!g_block_readable) {
        g_scan.unread++;
        return 0;
    }
    return o2n_safe_all_zero(p, n);
}

static bool scan_chunk(void *ctx, uint64_t addr) {
    (void)ctx;
    if (skipped(addr)) {
        g_scan.pooled++;
        return true;
    }
    g_scan.chunks++;
    int32_t z = o2n_commit_zero_runs(&g_o2n_commit, addr, RECLAIM_MIN_PAGES,
                                     scan_all_zero, add_run, NULL);
    if (z > 0)
        g_scan.zero_pages += (uint64_t)z;
    return g_nruns < RECLAIM_MAX_RUNS && g_run_bytes < g_scan.want &&
           g_scan.chunks < RECLAIM_SCAN_CHUNKS;
}

static void own_range(void) {
    u64 alias = 0, size = 0;
    if (R_FAILED(svcGetInfo(&alias, InfoType_AliasRegionAddress, CUR_PROCESS_HANDLE, 0)) ||
        R_FAILED(svcGetInfo(&size, InfoType_AliasRegionSize, CUR_PROCESS_HANDLE, 0)) ||
        !size)
        return;
    uint64_t hi = alias + size;
    if (g_o2n_gate.lazy) {
        uint64_t cap = g_o2n_gate.lazy_side ? g_o2n_gate.lazy_side : g_o2n_gate.lazy_b;
        if (cap < hi)
            hi = cap;
    }
    g_own_lo = (alias + OWN_CHUNK - 1u) & ~(OWN_CHUNK - 1u);
    g_own_hi = hi & ~(OWN_CHUNK - 1u);
    if (g_own_hi <= g_own_lo)
        g_own_lo = g_own_hi = 0u;
}

static void add_span(void *ctx, uint64_t addr, uint64_t size) {
    (void)ctx;
    if (g_nspans < OWN_MAX_SPANS) {
        g_spans[g_nspans].addr = addr;
        g_spans[g_nspans].size = size;
        g_nspans++;
    } else {
        g_spans_full = true;
    }
}

static int span_cmp(const void *a, const void *b) {
    const Run *ra = (const Run *)a;
    const Run *rb = (const Run *)b;
    if (ra->addr < rb->addr)
        return -1;
    if (ra->addr > rb->addr)
        return 1;
    return 0;
}

static bool own_spans(void) {
    g_nspans = 0u;
    g_spans_full = false;
    o2n_nvn_pool_spans(add_span, NULL);
    if (g_spans_full)
        return false;
    if (g_nspans > 1u) {
        qsort(g_spans, g_nspans, sizeof(g_spans[0]), span_cmp);
        uint32_t out = 0u;
        for (uint32_t i = 1u; i < g_nspans; i++) {
            uint64_t end = g_spans[out].addr + g_spans[out].size;
            if (g_spans[i].addr <= end) {
                uint64_t nend = g_spans[i].addr + g_spans[i].size;
                if (nend > end)
                    g_spans[out].size = nend - g_spans[out].addr;
            } else {
                g_spans[++out] = g_spans[i];
            }
        }
        g_nspans = out + 1u;
    }
    return true;
}

static bool in_spans(uint64_t addr, uint64_t size) {
    uint32_t lo = 0u, hi = g_nspans;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2u;
        if (g_spans[mid].addr + g_spans[mid].size <= addr)
            lo = mid + 1u;
        else
            hi = mid;
    }
    return lo < g_nspans && g_spans[lo].addr < addr + size;
}

static int own_chunk_zero(uint64_t addr) {
    for (uint64_t off = 0; off < OWN_CHUNK; off += OWN_PAGE) {
        int z = o2n_safe_all_zero((const void *)(uintptr_t)(addr + off), OWN_PAGE);
        if (z != 1)
            return z;
    }
    return 1;
}

static void own_run_end(void) {
    if (g_own_run_size && g_nruns < RECLAIM_MAX_RUNS && g_run_bytes < g_scan.want)
        add_run(NULL, g_own_run, g_own_run_size);
    g_own_run_size = 0u;
}

static void own_run_add(uint64_t c) {
    if (!g_own_on)
        return;
    if (g_own_run_size &&
        (g_own_run + g_own_run_size != c || g_own_run_size >= OWN_RUN_MAX))
        own_run_end();
    if (!g_own_run_size)
        g_own_run = c;
    g_own_run_size += OWN_CHUNK;
}

static uint64_t own_scan_part(uint64_t from, uint64_t to, uint32_t *budget) {
    uint64_t at = from;
    while (at < to && *budget > 0u) {
        MemoryInfo mi = {0};
        u32 pi = 0;
        g_own.queries++;
        if (R_FAILED(svcQueryMemory(&mi, &pi, at)) || mi.addr + mi.size <= at)
            return to;
        uint64_t bend = (mi.addr + mi.size < to) ? (mi.addr + mi.size) : to;
        if (mi.type == 0x05u && mi.perm == Perm_Rw && mi.attr == 0u) {
            uint64_t c = (at + OWN_CHUNK - 1u) & ~(OWN_CHUNK - 1u);
            for (; c + OWN_CHUNK <= bend; c += OWN_CHUNK) {
                if (*budget == 0u) {
                    own_run_end();
                    return c;
                }
                (*budget)--;
                if (in_spans(c, OWN_CHUNK)) {
                    g_own.pooled += OWN_CHUNK;
                    own_run_end();
                    continue;
                }
                if (o2n_zram_in_store(c, OWN_CHUNK)) {
                    own_run_end();
                    continue;
                }
                if (o2n_gb_is_out(&g_o2n_gb, c)) {
                    g_own.out += OWN_CHUNK;
                    own_run_end();
                    continue;
                }
                g_own.read += OWN_CHUNK;
                int z = own_chunk_zero(c);
                if (z < 0) {
                    g_own.unread += OWN_CHUNK;
                    own_run_end();
                } else if (z != 0) {
                    g_own.zero += OWN_CHUNK;
                    own_run_add(c);
                } else {
                    own_run_end();
                }
            }
        }
        own_run_end();
        at = mi.addr + mi.size;
    }
    return at < to ? at : to;
}

static void own_scan(void) {
    memset(&g_own, 0, sizeof(g_own));
    if (!g_own_hi)
        return;
    if (!own_spans()) {
        g_own.too_many_pools = true;
        return;
    }
    uint32_t budget = RECLAIM_SCAN_CHUNKS;
    uint64_t start = (g_own_cursor >= g_own_lo && g_own_cursor < g_own_hi) ? g_own_cursor : g_own_lo;
    g_own_run_size = 0u;
    uint64_t at = own_scan_part(start, g_own_hi, &budget);
    if (at >= g_own_hi && budget > 0u && start > g_own_lo)
        at = own_scan_part(g_own_lo, start, &budget);
    own_run_end();
    g_own_cursor = (at >= g_own_hi) ? g_own_lo : at;
}

static void held_range(void *ctx, uint64_t addr, uint64_t size) {
    skip_range(ctx, addr, size);
    if (!g_own_on || !size)
        return;
    if (g_nheld_own < OWN_MAX_HELD) {
        g_held_own[g_nheld_own].addr = addr;
        g_held_own[g_nheld_own].size = size;
        g_nheld_own++;
    } else {
        g_held_full = true;
    }
}

static bool held_by_svc(uint64_t addr, uint64_t size) {
    for (uint32_t i = 0; i < g_nheld_own; i++) {
        if (g_held_own[i].addr < addr + size && addr < g_held_own[i].addr + g_held_own[i].size)
            return true;
    }
    return false;
}

static void prescan(uint64_t want) {
    g_nruns = 0u;
    g_run_bytes = 0u;
    memset(&g_scan, 0, sizeof(g_scan));
    g_scan.want = want;
    g_block_lo = g_block_hi = 0u;
    memset(g_skip, 0, g_skip_words * sizeof(uint64_t));
    o2n_nvn_pool_spans(skip_range, NULL);
    (void)o2n_commit_scan(&g_o2n_commit, &g_cursor, scan_chunk, NULL);
    own_scan();
}

static void log_scan(void) {
    O2N_INFO("memory reclaim: scan: %lu chunks (%lu pooled, %lu unread, %lu queries), "
             "%lu MiB all-zero pages, %lu MiB in %u runs (min %u pages, want %lu MiB)",
             (unsigned long)g_scan.chunks, (unsigned long)g_scan.pooled,
             (unsigned long)g_scan.unread, (unsigned long)g_scan.queries,
             (unsigned long)((g_scan.zero_pages << 12) >> 20),
             (unsigned long)(g_run_bytes >> 20), g_nruns, RECLAIM_MIN_PAGES,
             (unsigned long)(g_scan.want >> 20));
    if (g_own.too_many_pools) {
        O2N_INFO("memory reclaim: own-memory scan skipped (more than %u NVN pools)", OWN_MAX_SPANS);
    } else if (g_own.read || g_own.pooled || g_own.out) {
        O2N_INFO_LONG("memory reclaim: own-memory scan (%s): read %lu MiB, pooled %lu MiB, out %lu MiB, "
                      "unread %lu MiB, zero %lu MiB, %lu queries",
                      g_own_on ? "own-memory reclaims: given back" : "counted, not given back",
                      (unsigned long)(g_own.read >> 20), (unsigned long)(g_own.pooled >> 20),
                      (unsigned long)(g_own.out >> 20), (unsigned long)(g_own.unread >> 20),
                      (unsigned long)(g_own.zero >> 20), (unsigned long)g_own.queries);
    }
    if (g_own_on) {
        O2N_INFO_LONG("memory reclaim: own-memory totals: %lu MiB in %lu runs (busy %lu, not zero %lu, "
                      "failed %lu, skipped %lu, refused %lu, faults %lu)",
                      (unsigned long)(g_stat.own_bytes >> 20), (unsigned long)g_stat.own_runs,
                      (unsigned long)g_stat.own_busy, (unsigned long)g_stat.own_not_zero,
                      (unsigned long)g_stat.own_failed, (unsigned long)g_stat.own_skipped,
                      (unsigned long)g_stat.own_refused,
                      (unsigned long)__atomic_load_n(&g_o2n_gb.faults, __ATOMIC_RELAXED));
        if (g_stat.kept_runs || g_stat.kept_changed || g_stat.kept_busy || g_stat.kept_failed ||
            g_stat.kept_skipped || g_stat.kept_refused || g_stat.kept_locked || g_stat.kept_reused_left) {
            O2N_INFO_LONG("memory reclaim: kept pool data totals: %lu MiB in %lu runs (%lu reused, %lu reused left), "
                          "changed %lu, busy %lu, failed %lu, skipped %lu, refused %lu, locked %lu",
                          (unsigned long)(g_stat.kept_bytes >> 20), (unsigned long)g_stat.kept_runs,
                          (unsigned long)g_stat.kept_reused_runs, (unsigned long)g_stat.kept_reused_left,
                          (unsigned long)g_stat.kept_changed, (unsigned long)g_stat.kept_busy,
                          (unsigned long)g_stat.kept_failed, (unsigned long)g_stat.kept_skipped,
                          (unsigned long)g_stat.kept_refused, (unsigned long)g_stat.kept_locked);
        }
    }
}

static bool plain(uint64_t addr, uint64_t size) {
    bool heap = o2n_heap_inside(addr, size);
    uint64_t end = addr + size;
    uint64_t a = addr;
    while (a < end) {
        MemoryInfo mi = {0};
        u32 pi = 0;
        if (R_FAILED(svcQueryMemory(&mi, &pi, a)) || mi.addr + mi.size <= a)
            return false;
        if (!((mi.type == 0x05u) || (mi.type == MemType_ModuleCodeMutable && heap)) ||
            mi.perm != Perm_Rw || mi.attr != 0u)
            return false;
        a = mi.addr + mi.size;
    }
    return true;
}

static uint32_t protect(uint64_t addr, uint64_t size, bool writable) {
    return svcSetMemoryPermission((void *)(uintptr_t)addr, size, writable ? Perm_Rw : Perm_R);
}

static int plain_all_zero(const void *p, size_t n) {
    const volatile uint64_t *w = (const volatile uint64_t *)p;
    size_t count = n / 8u;
    for (size_t i = 0; i < count; i++) {
        if (w[i] != 0u)
            return 0;
    }
    return 1;
}

static int kept_batch(uint32_t *next, uint64_t want, uint64_t *got,
                      u64 t0, uint64_t pause_ns, bool reused) {
    if (!o2n_nvn_kept_trylock()) {
        g_stat.kept_locked++;
        return 2;
    }
    O2nGbKeep *k = &g_o2n_gb_keep;
    uint32_t i = *next;
    int more = 0;
    while (i < k->n && *got < want) {
        O2nGbKept e = k->e[i];
        if (in_spans(e.addr, e.size) || held_by_svc(e.addr, e.size)) {
            g_stat.kept_skipped++;
            i++;
            continue;
        }
        bool was_reused = o2n_gb_kept_reused(k, &g_o2n_gb, e.addr, e.size);
        if (was_reused && !reused) {
            g_stat.kept_reused_left++;
            i++;
            continue;
        }
        O2nReclaimResult r = o2n_gb_reclaim_kept(k, &g_o2n_gb, &e, &k_ops, o2n_gb_hash);
        if (r == O2N_RECLAIM_DONE) {
            *got += e.size;
            g_stat.kept_runs++;
            if (was_reused)
                g_stat.kept_reused_runs++;
            g_stat.kept_bytes += e.size;
            o2n_nvn_kept_given(e.size);
            o2n_gb_keep_remove(k, &g_o2n_gb, i);
        } else if (r == O2N_RECLAIM_NOT_ZERO) {
            g_stat.kept_changed++;
            o2n_gb_keep_remove(k, &g_o2n_gb, i);
        } else if (r == O2N_RECLAIM_BUSY) {
            g_stat.kept_busy++;
            o2n_gb_keep_remove(k, &g_o2n_gb, i);
        } else {
            g_stat.kept_failed++;
            i++;
        }
        if (armTicksToNs(armGetSystemTick() - t0) >= pause_ns) {
            more = (i < k->n && *got < want) ? 1 : 0;
            break;
        }
    }
    o2n_nvn_kept_unlock();
    *next = i;
    return more;
}

static bool batch(uint32_t *next, uint64_t want, uint64_t *got,
                  uint64_t pause_ns, int kept, int *more) {
    uint32_t handles[O2N_GATE_MAX_THREADS];
    bool paused[O2N_GATE_MAX_THREADS];
    uint32_t later[O2N_GATE_MAX_THREADS];
    uint32_t n = o2n_gate_threads(handles, O2N_GATE_MAX_THREADS);
    uint32_t nlater = 0u;
    u64 self = 0u;
    (void)svcGetThreadId(&self, CUR_THREAD_HANDLE);

    g_o2n_reclaim_step = "the pause lock";
    o2n_pause_lock();
    u64 t0 = armGetSystemTick();
    g_o2n_reclaim_step = "pausing the game's threads";

    bool ok = true;
    for (uint32_t i = 0; i < n; i++) {
        paused[i] = false;
        u64 tid = 0u;
        if (R_SUCCEEDED(svcGetThreadId(&tid, handles[i])) && tid == self) {
            g_stat.last_rc = 0xffffffffu;
            ok = false;
            continue;
        }
        Result rc = svcSetThreadActivity(handles[i], ThreadActivity_Paused);
        if (R_SUCCEEDED(rc)) {
            paused[i] = true;
            continue;
        }
        if (rc == KERNELRESULT(InvalidHandle))
            continue;
        s32 idx = 0;
        if (R_SUCCEEDED(svcWaitSynchronization(&idx, &handles[i], 1, 0)))
            continue;
        if (rc == KERNELRESULT(InvalidState)) {
            later[nlater++] = i;
            continue;
        }
        g_stat.last_rc = rc;
        ok = false;
    }

    for (uint32_t k = 0; ok && k < nlater; k++) {
        uint32_t i = later[k];
        Result rc = svcSetThreadActivity(handles[i], ThreadActivity_Paused);
        if (R_SUCCEEDED(rc)) {
            paused[i] = true;
        } else if (rc != KERNELRESULT(InvalidState) && rc != KERNELRESULT(InvalidHandle)) {
            g_stat.last_rc = rc;
            ok = false;
        }
    }

    g_o2n_reclaim_step = "giving back, the game paused";
    bool own_ok = false;
    if (ok) {
        memset(g_skip, 0, g_skip_words * sizeof(uint64_t));
        o2n_nvn_pool_spans(skip_range, NULL);
        g_nheld_own = 0u;
        g_held_full = false;
        if (!o2n_gate_inflight(held_range, NULL)) {
            g_stat.refused++;
            ok = false;
        }
        own_ok = ok && g_own_on && !g_held_full && own_spans();
    }

    if (ok && kept == 3) {
        g_stat.pauses++;
        while (*next < g_nzc) {
            uint32_t i = (*next)++;
            if (skipped(g_zc[i]))
                o2n_zram_forget(g_zr[i]);
            else
                *got += o2n_zram_commit(g_zc[i], g_zr[i], &k_ops);
            g_zr[i] = 0u;
            if (armTicksToNs(armGetSystemTick() - t0) >= pause_ns)
                break;
        }
    } else if (ok && kept) {
        g_stat.pauses++;
        if (own_ok) {
            *more = kept_batch(next, want, got, t0, pause_ns, kept == 2);
        } else {
            g_stat.kept_refused++;
            *more = 0;
        }
    } else if (ok) {
        g_stat.pauses++;
        while (*next < g_nruns && *got < want) {
            const Run *r = &g_runs[(*next)++];
            if (!o2n_commit_inside(&g_o2n_commit, r->addr)) {
                if (!own_ok) {
                    g_stat.own_refused++;
                    continue;
                }
                if (in_spans(r->addr, r->size) || held_by_svc(r->addr, r->size) ||
                    o2n_zram_in_store(r->addr, r->size)) {
                    g_stat.own_skipped++;
                    continue;
                }
                O2nReclaimResult res = o2n_gb_reclaim(&g_o2n_gb, r->addr, r->size, &k_ops);
                if (res == O2N_RECLAIM_DONE) {
                    *got += r->size;
                    g_stat.own_runs++;
                    g_stat.own_bytes += r->size;
                } else if (res == O2N_RECLAIM_BUSY) {
                    g_stat.own_busy++;
                } else if (res == O2N_RECLAIM_NOT_ZERO) {
                    g_stat.own_not_zero++;
                } else {
                    g_stat.own_failed++;
                }
                if (armTicksToNs(armGetSystemTick() - t0) >= pause_ns)
                    break;
                continue;
            }
            if (skipped(r->addr)) {
                g_stat.skipped++;
                continue;
            }
            O2nReclaimResult res = o2n_commit_reclaim(&g_o2n_commit, r->addr, r->size, &k_ops);
            if (res == O2N_RECLAIM_DONE) {
                *got += r->size;
                g_stat.runs++;
            } else if (res == O2N_RECLAIM_BUSY) {
                g_stat.busy++;
            } else if (res == O2N_RECLAIM_NOT_ZERO) {
                g_stat.not_zero++;
            } else {
                g_stat.failed++;
            }
            if (armTicksToNs(armGetSystemTick() - t0) >= pause_ns)
                break;
        }
    }

    g_o2n_reclaim_step = "resuming the game's threads";
    for (uint32_t i = 0; i < n; i++) {
        if (paused[i])
            (void)svcSetThreadActivity(handles[i], ThreadActivity_Runnable);
    }
    uint64_t ns = armTicksToNs(armGetSystemTick() - t0);
    o2n_pause_unlock();
    g_o2n_reclaim_step = "between pauses";

    __atomic_fetch_add(&g_stat.pause_ns_total, ns, __ATOMIC_RELAXED);
    if (ns > g_stat.pause_ns_max)
        g_stat.pause_ns_max = ns;
    return ok;
}

static void low_enter(LowPrio *l) {
    memset(l, 0, sizeof(*l));
    s32 ideal = 0;
    if (R_SUCCEEDED(svcGetThreadCoreMask(&ideal, &l->mask, CUR_THREAD_HANDLE))) {
        if (R_SUCCEEDED(svcSetThreadCoreMask(CUR_THREAD_HANDLE, -3, RECLAIM_SCAN_CORES)))
            l->wide = true;
    }
    if (R_SUCCEEDED(svcGetThreadPriority(&l->prio, CUR_THREAD_HANDLE))) {
        uint32_t exp = 0u;
        if (__atomic_compare_exchange_n(&g_o2n_reclaim_low, &exp, 1u, false,
                                        __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            if (R_SUCCEEDED(svcSetThreadPriority(CUR_THREAD_HANDLE, RECLAIM_SCAN_PRIORITY)))
                l->low = true;
            else
                __atomic_store_n(&g_o2n_reclaim_low, 0u, __ATOMIC_RELEASE);
        }
    }
}

static void low_leave(const LowPrio *l) {
    if (l->wide)
        (void)svcSetThreadCoreMask(CUR_THREAD_HANDLE, -3, l->mask);
    if (l->low) {
        (void)svcSetThreadPriority(CUR_THREAD_HANDLE, (u32)l->prio);
        uint32_t exp = 1u;
        (void)__atomic_compare_exchange_n(&g_o2n_reclaim_low, &exp, 0u, false,
                                          __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
    }
}

static void prescan_low(uint64_t want) {
    LowPrio l;
    low_enter(&l);
    if (!g_stat.bg_noted) {
        g_stat.bg_noted = true;
        O2N_INFO("memory reclaim: background scan at prio 0x%x, cores 0x%x (%s); "
                 "light pause %lu us / gap %lu ms above %lu MiB, normal pause %lu ms / gap %lu ms",
                 RECLAIM_SCAN_PRIORITY, RECLAIM_SCAN_CORES,
                 l.low ? "set" : "kept own",
                 (unsigned long)(RECLAIM_LIGHT_PAUSE_NS / 1000ull),
                 (unsigned long)(RECLAIM_LIGHT_GAP_NS / 1000000ull),
                 (unsigned long)(RECLAIM_LIGHT >> 20),
                 (unsigned long)(RECLAIM_BG_PAUSE_NS / 1000000ull),
                 (unsigned long)(RECLAIM_BG_GAP_NS / 1000000ull));
    }
    prescan(want);
    low_leave(&l);
}

static void mark(bool *done, const char *what) {
    if (*done)
        return;
    *done = true;
    u64 tid = 0u;
    (void)svcGetThreadId(&tid, CUR_THREAD_HANDLE);
    O2N_INFO("memory reclaim: %s (thread %lu; if the log ends here, that step never ended)",
             what, (unsigned long)tid);
    if (tid == g_o2n_launcher_tid)
        o2n_logfile_pump();
}

static bool oom_hurry(bool background) {
    return background && __atomic_load_n(&g_o2n_commit.oom_want, __ATOMIC_ACQUIRE) != 0u;
}

static bool zram_pick(void *ctx, uint64_t addr) {
    (void)ctx;
    uint64_t idx = (addr - g_o2n_commit.base) >> g_o2n_commit.shift;
    if (!skipped(addr) && !o2n_commit_has_holes(&g_o2n_commit, addr) &&
        o2n_zram_candidate(idx)) {
        g_zc[g_nzc++] = addr;
    }
    return g_nzc < ZRAM_BATCH;
}

static void zram_lap_check(O2nZlapLevel level) {
    u64 now = armGetSystemTick();
    if (!g_zlap) {
        g_zlap = now;
        return;
    }
    if (o2n_zlap_due(level, g_nzc, ZRAM_BATCH, armTicksToNs(now - g_zlap))) {
        g_zlap = now;
        o2n_zram_lap(level == O2N_ZLAP_WAITING);
    }
}

static void zram_pass(uint64_t want, uint64_t *got, uint64_t pause_ns,
                      uint64_t gap_ns, bool background, bool waiting) {
    O2nZlapLevel level = waiting ? O2N_ZLAP_WAITING
                                 : ((background && !g_pace.short_laps) ? O2N_ZLAP_CALM : O2N_ZLAP_SHORT);
    bool live = o2n_heap_alias_on();
    uint32_t rounds = (background && live) ? g_pace.zram_rounds : ZRAM_ROUNDS;
    uint64_t zgap = (background && live) ? g_pace.zram_gap_ns : gap_ns;
    uint32_t probed = 0u;

    for (uint32_t round = 0u;
         round < rounds && *got < want && resource_left() > RECLAIM_RESOURCE_SPARE &&
         o2n_zram_may_give(!background || g_pace.ignore_hold);
         round++) {
        if (background && live)
            g_stat.zr_rounds++;
        if (live) {
            o2n_zram_reserve_tidy();
            memset(g_skip, 0, g_skip_words * sizeof(uint64_t));
            o2n_nvn_gpu_spans(skip_range, NULL);
            uint32_t n = o2n_zram_cold(g_zc, ZRAM_BATCH, background ? g_pace.probe_ns : 0u);
            if (n && !background) {
                for (uint32_t i = 0; i < n && *got < want; i++)
                    *got += o2n_zram_squeeze(g_zc[i], false);
                svcSleepThread((s64)gap_ns);
                continue;
            }
            if (n && background) {
                mark(&g_mark_copy, "first compression copy starts");
                for (uint32_t i = 0; i < n; i++) {
                    g_zr[i] = 0u;
                    if (!oom_hurry(background) && o2n_zram_copy_cold(g_zc[i])) {
                        LowPrio l;
                        low_enter(&l);
                        g_zr[i] = o2n_zram_pack_copied(g_zc[i]);
                        low_leave(&l);
                    }
                }
                mark(&g_mark_give, "first compression give-back starts");
                for (uint32_t i = 0; i < n; i++) {
                    *got += o2n_zram_evict(g_zc[i], g_zr[i]);
                    g_zr[i] = 0u;
                }
                if (oom_hurry(background))
                    return;
                svcSleepThread((s64)zgap);
                continue;
            }
            if (!n && background) {
                if (((uint64_t)o2n_zram_probing() << g_o2n_commit.shift) >= want - *got ||
                    probed >= g_pace.probe_step)
                    return;
                probed += ZRAM_BATCH;
                g_nzc = 0u;
                (void)o2n_commit_scan(&g_o2n_commit, &g_zcursor, zram_pick, NULL);
                zram_lap_check(level);
                for (uint32_t i = 0; i < g_nzc; i++)
                    (void)o2n_zram_probe(g_zc[i]);
                if (!g_nzc)
                    return;
                svcSleepThread((s64)zgap);
                continue;
            }
        }

        g_nzc = 0u;
        memset(g_skip, 0, g_skip_words * sizeof(uint64_t));
        o2n_nvn_gpu_spans(skip_range, NULL);
        (void)o2n_commit_scan(&g_o2n_commit, &g_zcursor, zram_pick, NULL);
        zram_lap_check(level);
        if (!g_nzc)
            return;
        if (live && !background) {
            for (uint32_t i = 0; i < g_nzc && *got < want; i++)
                *got += o2n_zram_squeeze(g_zc[i], true);
            svcSleepThread((s64)gap_ns);
            continue;
        }
        mark(&g_mark_copy, "first compression copy starts");
        for (uint32_t i = 0; i < g_nzc; i++) {
            if (oom_hurry(background)) {
                g_zr[i] = 0u;
            } else if (background) {
                LowPrio l;
                low_enter(&l);
                g_zr[i] = o2n_zram_prepare(g_zc[i]);
                low_leave(&l);
            } else {
                g_zr[i] = o2n_zram_prepare(g_zc[i]);
            }
        }
        mark(&g_mark_give, "first compression give-back starts");
        if (live) {
            uint32_t next = 0u;
            while (next < g_nzc && !oom_hurry(background) && *got < want) {
                *got += o2n_zram_commit_live(g_zc[next], g_zr[next]);
                g_zr[next] = 0u;
                next++;
            }
            while (next < g_nzc) {
                o2n_zram_forget(g_zr[next]);
                g_zr[next] = 0u;
                next++;
            }
            if (oom_hurry(background))
                return;
            svcSleepThread((s64)gap_ns);
            continue;
        }
        uint32_t next = 0u;
        int more = 0;
        while (next < g_nzc) {
            bool ok = batch(&next, want, got, pause_ns, 3, &more);
            if (!ok || oom_hurry(background)) {
                while (next < g_nzc) {
                    o2n_zram_forget(g_zr[next]);
                    g_zr[next] = 0u;
                    next++;
                }
                return;
            }
            if (next < g_nzc)
                svcSleepThread((s64)gap_ns);
        }
    }
}

static uint64_t pass(uint64_t want, bool background, bool light, bool failed, const char *who) {
    static uint32_t slow_told = 0u;
    if (!g_ready || !g_o2n_commit.enabled || !want ||
        __atomic_exchange_n(&g_busy, 1u, __ATOMIC_ACQUIRE) != 0u)
        return 0u;
    if (want > RECLAIM_MAX_PASS)
        want = RECLAIM_MAX_PASS;
    u64 p0 = armGetSystemTick();
    mark(&g_mark_pass, "first pass starts");
    g_o2n_reclaim_step = "scanning";
    if (background)
        prescan_low(want + want / 4u);
    else
        prescan(want + want / 4u);
    u64 p_scan = armGetSystemTick();

    light = light && background;
    uint64_t pause_ns, gap_ns;
    if (light) {
        pause_ns = RECLAIM_LIGHT_PAUSE_NS;
        gap_ns = RECLAIM_LIGHT_GAP_NS;
        g_stat.light_passes++;
    } else if (background) {
        pause_ns = RECLAIM_BG_PAUSE_NS;
        gap_ns = RECLAIM_BG_GAP_NS;
    } else {
        pause_ns = RECLAIM_PAUSE_NS;
        gap_ns = RECLAIM_GAP_NS;
        __atomic_fetch_add(&g_stat.urgent_passes, 1u, __ATOMIC_RELAXED);
        if (failed)
            __atomic_fetch_add(&g_stat.waited_passes, 1u, __ATOMIC_RELAXED);
    }

    uint64_t got = 0u;
    bool stopped = false;
    uint32_t next = 0u;
    while (next < g_nruns && got < want && resource_left() > RECLAIM_RESOURCE_SPARE) {
        if (oom_hurry(background)) {
            g_stat.yielded++;
            stopped = true;
            break;
        }
        uint64_t prev = got;
        int more = 0;
        bool ok = batch(&next, want, &got, pause_ns, 0, &more);
        if (got > prev)
            o2n_commit_oom_freed(&g_o2n_commit);
        if (!ok) {
            stopped = true;
            break;
        }
        if (next < g_nruns && got < want)
            svcSleepThread((s64)gap_ns);
    }
    u64 p_zero = armGetSystemTick();
    uint64_t got_zero = got;

    for (int kind = 1; kind <= (failed ? 2 : 1); kind++) {
        if ((background && !g_pace.ignore_hold) || !g_own_on || stopped ||
            !__atomic_load_n(&g_o2n_gb_keep.n, __ATOMIC_RELAXED))
            break;
        uint32_t knext = 0u;
        uint32_t locked = 0u;
        int more = 1;
        while (more && got < want && resource_left() > RECLAIM_RESOURCE_SPARE) {
            uint64_t prev = got;
            bool ok = batch(&knext, want, &got, pause_ns, kind, &more);
            if (got > prev)
                o2n_commit_oom_freed(&g_o2n_commit);
            if (!ok) {
                stopped = true;
                break;
            }
            if (more == 2 && ++locked > 8u)
                break;
            if (more)
                svcSleepThread((s64)gap_ns);
        }
    }
    u64 p_keep = armGetSystemTick();
    uint64_t got_keep = got - got_zero;

    if (!stopped && got < want && o2n_zram_on()) {
        g_o2n_reclaim_step = "compressing";
        uint64_t r0 = g_stat.zr_rounds;
        u64 z0 = armGetSystemTick();
        zram_pass(want, &got, pause_ns, gap_ns, background, failed);
        uint64_t zns = armTicksToNs(armGetSystemTick() - z0);
        uint64_t slept = (g_stat.zr_rounds - r0) * g_pace.zram_gap_ns;
        g_stat.zr_work_ns += (zns > slept) ? (zns - slept) : 0u;
        if (oom_hurry(background))
            g_stat.yielded++;
    }
    if (got > 0u)
        o2n_commit_oom_freed(&g_o2n_commit);

    g_stat.passes++;
    g_stat.bytes += got;
    g_stat.last_bytes = got;
    g_o2n_reclaim_step = "none";
    u64 p_end = armGetSystemTick();
    uint64_t chunks = g_scan.chunks;
    uint64_t queries = g_scan.queries;
    uint32_t nruns = g_nruns;
    __atomic_store_n(&g_busy, 0u, __ATOMIC_RELEASE);

    if (!background && ms_between(p0, p_end) >= PASS_SLOW_MS && slow_told < PASS_SLOW_LINES) {
        slow_told++;
        O2N_INFO_LONG("memory reclaim: slow urgent pass (%s): %lu ms total "
                      "(scan %lu ms: %lu chunks, %lu queries, %u runs; zero %lu ms: %lu MiB; "
                      "kept %lu ms: %lu MiB; zram %lu ms: %lu MiB%s)",
                      who, (unsigned long)ms_between(p0, p_end),
                      (unsigned long)ms_between(p0, p_scan),
                      (unsigned long)chunks, (unsigned long)queries, nruns,
                      (unsigned long)ms_between(p_scan, p_zero), (unsigned long)(got_zero >> 20),
                      (unsigned long)ms_between(p_zero, p_keep), (unsigned long)(got_keep >> 20),
                      (unsigned long)ms_between(p_keep, p_end),
                      (unsigned long)((got - got_zero - got_keep) >> 20),
                      stopped ? "; stopped early" : "");
    }
    return got;
}

bool o2n_reclaim_oom_ready(void) {
    if (!g_oom_pass_at)
        return true;
    uint64_t gap = g_oom_pass_got ? RECLAIM_OOM_GAP_NS : RECLAIM_OOM_EMPTY_GAP_NS;
    return armTicksToNs(armGetSystemTick() - g_oom_pass_at) >= gap;
}

void o2n_reclaim_set_urgent_below(uint32_t mib) {
    g_urgent_below = (uint64_t)mib << 20;
}

void o2n_reclaim_tick(void) {
    u64 now = armGetSystemTick();
    if (!g_heap_sampled || armTicksToNs(now - g_heap_sampled) >= HEAP_SAMPLE_NS) {
        g_heap_sampled = now;
        struct mallinfo mi = mallinfo();
        uint64_t arena = (uint64_t)(size_t)mi.arena;
        if (arena > g_heap_most)
            g_heap_most = arena;
    }

    uint64_t left = free_bytes();
    uint32_t frame = __atomic_load_n(&g_o2n_gfx.frames, __ATOMIC_RELAXED);
    if (left < g_low_win) {
        g_low_win = left;
        g_low_win_frame = frame;
    }
    if (left < g_low_run) {
        g_low_run = left;
        g_low_run_frame = frame;
    }

    uint32_t oom = __atomic_exchange_n(&g_o2n_commit.oom_want, 0u, __ATOMIC_ACQ_REL);
    if (!g_ready || (left >= RECLAIM_BELOW && !oom)) {
        if (g_ready && g_o2n_commit.enabled && o2n_heap_alias_on())
            o2n_zram_reserve_tidy();
        if (oom)
            __atomic_fetch_add(&g_o2n_commit.oom_empty, 1u, __ATOMIC_RELEASE);
        return;
    }

    g_pace = o2n_rpace(left, o2n_zram_probing(), g_last_got);
    if (!oom && g_last_pass && armTicksToNs(now - g_last_pass) < g_pace.every_ns)
        return;
    g_last_pass = now;
    if (oom)
        g_stat.oom_passes++;

    uint64_t want = (left < RECLAIM_BELOW ? (RECLAIM_BELOW - left) : 0u) +
                    (oom ? RECLAIM_OOM_WANT : (64ull << 20));
    uint64_t passes0 = g_stat.passes;
    uint64_t refused0 = g_stat.refused;
    uint32_t rc0 = g_stat.last_rc;
    g_stat.last_rc = 0u;
    bool old_form = (left < g_urgent_below);
    uint64_t got = pass(want, !oom && !old_form, g_pace.light && !oom && !old_form, oom != 0u,
                        oom ? "for a failed map" : "below urgent threshold");
    if (!g_stat.last_rc)
        g_stat.last_rc = rc0;
    g_last_got = got;
    if (oom) {
        g_oom_pass_at = now;
        g_oom_pass_got = got;
    }
    if (g_stat.refused != refused0) {
        uint32_t why = o2n_gate_inflight_why();
        if ((why & O2N_GATE_REFUSED_NO_SLOT) && !(g_refused_told & O2N_GATE_REFUSED_NO_SLOT)) {
            g_refused_told |= O2N_GATE_REFUSED_NO_SLOT;
            O2N_INFO("memory reclaim: refused once because a game thread had no in-flight SVC slot");
        }
        if ((why & O2N_GATE_REFUSED_THREADS) && !(g_refused_told & O2N_GATE_REFUSED_THREADS)) {
            g_refused_told |= O2N_GATE_REFUSED_THREADS;
            O2N_ERR("memory reclaim: refused because the game thread table is full");
        }
        if ((why & O2N_GATE_REFUSED_IPC) && !(g_refused_told & O2N_GATE_REFUSED_IPC)) {
            g_refused_told |= O2N_GATE_REFUSED_IPC;
            O2N_INFO("memory reclaim: refused once because an in-flight IPC message could not be read");
        }
    }
    if (oom) {
        __atomic_store_n(&g_o2n_commit.oom_want, 0u, __ATOMIC_RELEASE);
        if (!got && ((g_stat.passes != passes0 && g_stat.refused == refused0) || !g_o2n_commit.enabled))
            __atomic_fetch_add(&g_o2n_commit.oom_empty, 1u, __ATOMIC_RELEASE);
    }

    if (got < (1ull << 20) && (g_stat.passes & (g_stat.passes - 1u)) != 0u)
        return;
    O2N_INFO("memory reclaim: pass %lu gave back %lu MiB (%lu MiB free before, %lu MiB total)",
             (unsigned long)g_stat.passes, (unsigned long)(got >> 20),
             (unsigned long)(left >> 20), (unsigned long)(g_stat.bytes >> 20));
    log_scan();
    if (g_stat.last_rc != 0u) {
        O2N_INFO("memory reclaim: pausing a thread failed (last rc 0x%x)", g_stat.last_rc);
        g_stat.last_rc = 0u;
    }
}

uint64_t o2n_reclaim_urgent_passes(void) {
    return __atomic_load_n(&g_stat.urgent_passes, __ATOMIC_RELAXED);
}

uint64_t o2n_reclaim_waited_passes(void) {
    return __atomic_load_n(&g_stat.waited_passes, __ATOMIC_RELAXED);
}

uint64_t o2n_reclaim_pause_ns(void) {
    return __atomic_load_n(&g_stat.pause_ns_total, __ATOMIC_RELAXED);
}

uint64_t o2n_reclaim_pauses(void) {
    return __atomic_load_n(&g_stat.pauses, __ATOMIC_RELAXED);
}

uint64_t o2n_reclaim_now(uint64_t want, bool failed) {
    if (!g_ready)
        return 0u;
    u64 now = armGetSystemTick();
    if (g_last_now && armTicksToNs(now - g_last_now) < RECLAIM_NOW_EVERY_NS)
        return 0u;
    g_last_now = now;
    return pass(want, false, false, failed, "on the graphics service thread for a GPU map");
}

void o2n_reclaim_log_status(bool final) {
    if (g_low_win != UINT64_MAX && (g_low_win < RECLAIM_BELOW || final)) {
        O2N_INFO("memory: lowest free %lu MiB (frame %u), run lowest %lu MiB (frame %u)",
                 (unsigned long)(g_low_win >> 20), g_low_win_frame,
                 (unsigned long)(g_low_run >> 20), g_low_run_frame);
    }
    g_low_win = UINT64_MAX;
    if (g_heap_most > g_heap_logged || final) {
        g_heap_logged = g_heap_most;
        O2N_INFO("memory: runtime heap peak %lu KiB of %u MiB",
                 (unsigned long)(g_heap_most >> 10), (unsigned)(O2N_LAUNCHER_HEAP >> 20));
    }
    if (!g_ready || !g_stat.passes)
        return;
    O2N_INFO_LONG("memory reclaim: %lu passes (%lu oom, %lu light), %lu MiB given back "
                  "(%lu runs, %lu pauses, max %lu us, total %lu ms, yielded %lu; busy %lu, not zero %lu, "
                  "failed %lu, skipped %lu, refused %lu)%s",
                  (unsigned long)g_stat.passes, (unsigned long)g_stat.oom_passes,
                  (unsigned long)g_stat.light_passes, (unsigned long)(g_stat.bytes >> 20),
                  (unsigned long)g_stat.runs, (unsigned long)g_stat.pauses,
                  (unsigned long)(g_stat.pause_ns_max / 1000ull),
                  (unsigned long)(g_stat.pause_ns_total / 1000000ull),
                  (unsigned long)g_stat.yielded, (unsigned long)g_stat.busy,
                  (unsigned long)g_stat.not_zero, (unsigned long)g_stat.failed,
                  (unsigned long)g_stat.skipped, (unsigned long)g_stat.refused,
                  final ? "; final" : "");
    if (g_stat.zr_rounds > 0u) {
        O2N_INFO("memory reclaim: zram %lu rounds (avg %lu us work), %lu urgent passes (%lu waited)",
                 (unsigned long)g_stat.zr_rounds,
                 (unsigned long)((g_stat.zr_work_ns / g_stat.zr_rounds) / 1000ull),
                 (unsigned long)g_stat.urgent_passes,
                 (unsigned long)g_stat.waited_passes);
    }
    log_scan();
}

static void restore_later(void *p) {
    RestoreArg *a = (RestoreArg *)p;
    svcSleepThread(5000000);
    a->rc = svcSetMemoryPermission((void *)(uintptr_t)a->addr, O2N_COMMIT_PAGE, Perm_Rw);
}

static bool self_test(void) {
    O2nCommit *c = &g_o2n_commit;
    uint64_t chunk = 1ull << c->shift;
    uint64_t page = O2N_COMMIT_PAGE;
    if (chunk < 16u * page || c->limit != 0u || !c->enabled) {
        O2N_INFO("memory reclaim self-test: skipped (chunk %lu KiB, limit %lu)",
                 (unsigned long)(chunk >> 10), (unsigned long)c->limit);
        return false;
    }
    o2n_summary_write("Stopped in the memory reclaim self-test at boot. See last.log.");
    O2N_INFO("memory reclaim self-test: starting at 0x%lx", (unsigned long)c->base);
    o2n_logfile_pump();

    uint64_t base = c->base;
    __atomic_store_n(&c->limit, 2u * chunk, __ATOMIC_RELEASE);
    bool ok = (o2n_commit_range(c, base, 2u * chunk) == 0u);
    volatile uint64_t *w = (volatile uint64_t *)(uintptr_t)base;
    w[0] = 0x0123456789abcdefull;

    MemoryInfo mi = {0};
    u32 pi = 0;
    if (ok) {
        O2nReclaimResult r1 = o2n_commit_reclaim(c, base + 4u * page, 4u * page, &k_ops);
        (void)svcQueryMemory(&mi, &pi, base + 5u * page);
        ok = (r1 == O2N_RECLAIM_DONE && mi.type == MemType_Unmapped &&
              w[(5u * page) / 8u] == 0u);
        w[(6u * page) / 8u] = 6u;
    }
    if (ok) {
        O2nReclaimResult r2 = o2n_commit_reclaim(c, base + 12u * page, 4u * page, &k_ops);
        O2nReclaimResult r3 = o2n_commit_reclaim(c, base + chunk, chunk, &k_ops);
        ok = (r2 == O2N_RECLAIM_DONE && r3 == O2N_RECLAIM_DONE &&
              w[(chunk + 64u) / 8u] == 0u);
    }

    RestoreArg ra = {base + 8u * page, 0u};
    if (ok) {
        (void)svcSetMemoryPermission((void *)(uintptr_t)ra.addr, page, Perm_R);
        Thread t;
        if (R_SUCCEEDED(threadCreate(&t, restore_later, &ra, NULL, 0x2000, 0x2c, -2)) &&
            R_SUCCEEDED(threadStart(&t))) {
            w[(8u * page) / 8u] = 8u;
            threadWaitForExit(&t);
            threadClose(&t);
            ok = (ra.rc == 0u && w[(8u * page) / 8u] == 8u && w[0] == 0x0123456789abcdefull);
        } else {
            (void)svcSetMemoryPermission((void *)(uintptr_t)ra.addr, page, Perm_Rw);
            ok = false;
        }
    }

    __atomic_store_n(&c->limit, 0u, __ATOMIC_RELEASE);
    (void)o2n_commit_release(c, o2n_heap_unmap);
    (void)svcQueryMemory(&mi, &pi, base);
    ok = ok && (mi.type == MemType_Unmapped);
    O2N_INFO("memory reclaim self-test: %s (state after release 0x%x)",
             ok ? "ok" : "FAILED", mi.type);
    return ok;
}

static bool own_self_test(void) {
    O2nGiveback *g = &g_o2n_gb;
    uint64_t side = g_o2n_gate.lazy_side;
    uint64_t a = side ? (side + O2N_SIDE_SIZE - (4ull << 20) - 4u * OWN_CHUNK) : 0u;
    if (!a || a < g->base || a + 2u * OWN_CHUNK > g->base + g->size || !g->bits)
        return false;
    if (o2n_commit_svc_map(a, 2u * OWN_CHUNK) != 0u)
        return false;

    uint64_t given0 = g->given, peak0 = g->peak, taken0 = g->taken;
    uint64_t faults0 = g->faults, rec0 = g->reclaimed;
    uint64_t rep0 = g_o2n_commit.repeats;

    o2n_summary_write("Stopped in the own-memory reclaim self-test at boot. See last.log.");
    O2N_INFO("memory reclaim: own-memory self-test starting at 0x%lx", (unsigned long)a);
    o2n_logfile_pump();

    __atomic_store_n(&g->own, 1u, __ATOMIC_RELEASE);
    volatile uint64_t *w = (volatile uint64_t *)(uintptr_t)a;
    w[OWN_CHUNK / 8u] = 0x5a5a5a5au;

    bool ok = (o2n_gb_reclaim(g, a, 2u * OWN_CHUNK, &k_ops) == O2N_RECLAIM_NOT_ZERO);
    w[OWN_CHUNK / 8u + 1u] = 0xa5a5a5a5u;

    MemoryInfo mi = {0};
    u32 pi = 0;
    if (ok) {
        O2nReclaimResult r = o2n_gb_reclaim(g, a, OWN_CHUNK, &k_ops);
        (void)svcQueryMemory(&mi, &pi, a);
        ok = (r == O2N_RECLAIM_DONE && mi.type == MemType_Unmapped && o2n_gb_is_out(g, a));
        if (ok)
            ok = (w[7] == 0u && !o2n_gb_is_out(g, a) && g->faults == faults0 + 1u);
    }

    RestoreArg ra = {a + 2u * OWN_PAGE, 0u};
    if (ok) {
        (void)svcSetMemoryPermission((void *)(uintptr_t)ra.addr, OWN_PAGE, Perm_R);
        Thread t;
        if (R_SUCCEEDED(threadCreate(&t, restore_later, &ra, NULL, 0x2000, 0x2c, -2)) &&
            R_SUCCEEDED(threadStart(&t))) {
            w[(2u * OWN_PAGE) / 8u] = 8u;
            threadWaitForExit(&t);
            threadClose(&t);
            ok = (ra.rc == 0u && w[(2u * OWN_PAGE) / 8u] == 8u &&
                  w[OWN_CHUNK / 8u] == 0x5a5a5a5au && w[OWN_CHUNK / 8u + 1u] == 0xa5a5a5a5u);
        } else {
            (void)svcSetMemoryPermission((void *)(uintptr_t)ra.addr, OWN_PAGE, Perm_Rw);
            ok = false;
        }
    }

    uint32_t urc = o2n_commit_svc_unmap(a, 2u * OWN_CHUNK);
    (void)o2n_gb_forget(g, a, 2u * OWN_CHUNK);
    g->given = given0;
    g->peak = peak0;
    g->taken = taken0;
    g->faults = faults0;
    g->reclaimed = rec0;
    g_o2n_commit.repeats = rep0;
    (void)svcQueryMemory(&mi, &pi, a);
    ok = ok && (urc == 0u && mi.type == MemType_Unmapped);
    if (!ok)
        __atomic_store_n(&g->own, 0u, __ATOMIC_RELEASE);
    O2N_INFO("memory reclaim: own-memory self-test -> %s (unmap 0x%x, state 0x%x)",
             ok ? "ok" : "FAILED", urc, mi.type);
    return ok;
}

void o2n_reclaim_own(void) {
    if (!g_ready || !g_own_hi || !o2n_nvn_gb_ready()) {
        O2N_INFO("memory reclaim: own-memory reclaim off");
        return;
    }
    if (!own_self_test()) {
        O2N_ERR("memory reclaim: own-memory self-test failed; off");
        return;
    }
    g_own_on = true;
    O2N_INFO("memory reclaim: own-memory reclaim on for 0x%lx..0x%lx (runs up to %u KiB)",
             (unsigned long)g_own_lo, (unsigned long)g_own_hi, (unsigned)(OWN_RUN_MAX >> 10));
}

bool o2n_reclaim_init(void) {
    O2nCommit *c = &g_o2n_commit;
    if (!c->bitmap)
        return false;
    size_t words = o2n_commit_bitmap_words(c->cap, c->shift);
    uint64_t *holes = calloc(words, sizeof(uint64_t));
    g_skip = calloc(words, sizeof(uint64_t));
    if (!holes || !g_skip) {
        free(holes);
        free(g_skip);
        g_skip = NULL;
        O2N_ERR("memory reclaim: out of memory for bitmaps");
        return false;
    }
    g_skip_words = words;
    own_range();
    o2n_commit_set_holes(c, holes);
    if (!self_test()) {
        o2n_commit_set_holes(c, NULL);
        free(holes);
        O2N_ERR("memory reclaim: self-test failed; off");
        return false;
    }
    g_ready = true;
    return true;
}
