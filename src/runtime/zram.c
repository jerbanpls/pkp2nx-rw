/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <malloc.h>
#include <string.h>
#include <switch.h>

#include "o2n/boot.h"
#include "o2n/codec.h"
#include "o2n/commit_boot.h"
#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/heapalias.h"
#include "o2n/log.h"
#include "o2n/reclaim.h"
#include "o2n/zheat.h"
#include "o2n/zram.h"

#define PAGE 0x1000u
#define ZSTACK 0x2000u
#define CAP(chunk) ((chunk) / 4u * 3u - 2u)
#define ZRAM_RESERVE_PAGES 64u
#define ZRAM_HOT_LAPS 8u
#define ZRAM_RATE_MAX 100u
#define ZRAM_HOLD_MIN_NS 2000000000ull
#define ZRAM_HOLD_MAX_NS 60000000000ull
#define RECENT 16u
#define PROBE_MAX 8192u

typedef struct {
    uint64_t chunk;
    u64 t0;
    u64 t1;
    u64 tid;
} ZRecent;

typedef struct {
    uint64_t lo;
    uint64_t hi;
    bool hit;
    bool gate;
    uint64_t at;
    uint64_t size;
    O2nGateNamer who;
} Named;

uint64_t g_o2n_zstack_top;

static struct {
    bool on;
    uint64_t store;
    uint64_t *pages;
    uint32_t npages;
    uint32_t cursor;
    uint64_t *skip;
    uint64_t *was;
    uint64_t *hot;
    bool backoff;
    uint8_t *heat;
    uint16_t *until;
    uint8_t *buf;
    uint8_t *ibuf;
    uint8_t *out;
    uint16_t *tab;

    uint64_t now;
    uint64_t store_pages;
    uint64_t made;
    uint64_t back;
    uint64_t small;
    uint64_t unread;
    uint64_t changed;
    uint64_t full;
    uint64_t failed;
    uint64_t bad;

    uint64_t saved;
    uint64_t back_ns_max;
    uint64_t back_ns_total;
    uint64_t again;
    uint64_t laps;
    uint64_t touched;
    uint64_t seen_far;

    uint64_t live;
    uint64_t named;
    uint64_t held;
    uint64_t pool_ok;

    uint64_t named_now;
    uint64_t unread_now;
    uint64_t wide_at;
    uint64_t wide_size;
    uint32_t unread_why;
    O2nGateNamer wide;

    uint64_t probed;
    uint64_t warm;
    uint64_t cold;
    uint32_t probing;

    uint64_t squeezed;
    uint64_t reserved;
    uint64_t tidied;

    u64 win_t;
    u64 hold_until;
    u64 hold_ns;
    uint32_t win_n;
    uint32_t rate_max;
    uint32_t holds;
} g_z;

static ZRecent g_recent[RECENT];
static uint32_t g_nrecent;
static uint64_t g_res[ZRAM_RESERVE_PAGES];

static struct {
    uint64_t addr;
    u64 t;
} g_probe[PROBE_MAX];
static uint32_t g_probe_head;
static uint32_t g_probe_n;

static void touched_check(void) {
    uint64_t far = __atomic_load_n(&g_o2n_commit.repeat_far, __ATOMIC_RELAXED);
    if (far == g_z.seen_far)
        return;
    g_z.seen_far = far;
    uint64_t chunk = (far - g_o2n_commit.base) & ~((1ull << g_o2n_commit.shift) - 1u);
    chunk += g_o2n_commit.base;
    uint32_t check = g_nrecent < 4u ? g_nrecent : 4u;
    for (uint32_t i = 0; i < check; i++) {
        uint32_t k = (g_nrecent - 1u - i) % RECENT;
        if (g_recent[k].chunk == chunk) {
            g_z.touched++;
            return;
        }
    }
}

static uint8_t *store_at(uint32_t rec) {
    return (uint8_t *)(uintptr_t)(g_z.store + (uint64_t)(rec - 1u) * PAGE);
}

static uint32_t rec_pages(uint32_t rec) {
    const uint8_t *b = store_at(rec);
    uint32_t n = (uint32_t)b[0] | ((uint32_t)b[1] << 8);
    return (n + 2u + PAGE - 1u) / PAGE;
}

static bool page_used(uint32_t p) {
    uint64_t w = __atomic_load_n(&g_z.pages[p / 64u], __ATOMIC_ACQUIRE);
    return (w & (1ull << (p % 64u))) != 0u;
}

/* Sets or clears the bits of pages p to p + n, a word of the map at a time. */
static void pages_mark(uint32_t p, uint32_t n, bool used) {
    while (n != 0u) {
        const uint32_t bit = p % 64u;
        const uint32_t here = n < 64u - bit ? n : 64u - bit;
        const uint64_t mask = (~0ull >> (64u - here)) << bit;
        uint64_t *word = &g_z.pages[p / 64u];
        if (used)
            __atomic_fetch_or(word, mask, __ATOMIC_ACQ_REL);
        else
            __atomic_fetch_and(word, ~mask, __ATOMIC_ACQ_REL);
        p += here;
        n -= here;
    }
}

/* Takes the first n free pages in a row (n: 1 at least) that lie in [from, end). */
static uint32_t pages_take(uint32_t from, uint32_t end, uint32_t n) {
    uint32_t row = 0u; /* free pages up to and with p */
    for (uint32_t p = from; p < end; p++) {
        row = page_used(p) ? 0u : row + 1u;
        if (row != 0u && row == n) {
            const uint32_t first = p + 1u - n;
            pages_mark(first, n, true);
            return first;
        }
    }
    return UINT32_MAX;
}

/* Of the store without its reserve: on from the last place, then from the start. */
static uint32_t store_alloc(uint32_t n) {
    const uint32_t top = g_z.npages - ZRAM_RESERVE_PAGES;
    uint32_t p = pages_take(g_z.cursor, top, n);
    if (p == UINT32_MAX && g_z.cursor != 0u)
        p = pages_take(0u, top, n);
    if (p != UINT32_MAX)
        g_z.cursor = p + n;
    return p;
}

static uint32_t reserve_alloc(uint32_t n) {
    return pages_take(g_z.npages - ZRAM_RESERVE_PAGES, g_z.npages, n);
}

static void pages_clear(uint32_t p, uint32_t n) {
    pages_mark(p, n, false);
}

static void store_free(uint32_t rec) {
    uint32_t n = rec_pages(rec);
    uint32_t p = rec - 1u;
    if (p < g_z.npages - ZRAM_RESERVE_PAGES)
        (void)o2n_commit_svc_unmap(g_z.store + (uint64_t)p * PAGE, (uint64_t)n * PAGE);
    pages_clear(p, n);
    __atomic_fetch_sub(&g_z.store_pages, n, __ATOMIC_RELAXED);
}

static void skip_set(uint64_t idx) {
    __atomic_fetch_or(&g_z.skip[idx / 64u], 1ull << (idx % 64u), __ATOMIC_RELAXED);
}

static void keep_out(uint64_t idx) {
    if (g_z.heat) {
        const uint16_t now = (uint16_t)__atomic_load_n(&g_z.laps, __ATOMIC_RELAXED);
        const uint16_t u = __atomic_load_n(&g_z.until[idx], __ATOMIC_RELAXED);
        const uint16_t end = (uint16_t)(now + ZRAM_HOT_LAPS); /* unless it is out for longer */
        if (!o2n_zheat_out(u, now) ||
            (uint16_t)(u - now) > o2n_zheat_laps(O2N_ZHEAT_MAX) ||
            o2n_zheat_out(end, u)) {
            __atomic_store_n(&g_z.until[idx], end, __ATOMIC_RELAXED);
        }
    }
    __atomic_fetch_or(&g_z.hot[idx / 64u], 1ull << (idx % 64u), __ATOMIC_RELEASE);
    skip_set(idx);
}

static void hot_again(uint64_t idx) {
    if (g_z.heat) {
        uint16_t now = (uint16_t)__atomic_load_n(&g_z.laps, __ATOMIC_RELAXED);
        uint8_t l = __atomic_load_n(&g_z.heat[idx], __ATOMIC_RELAXED);
        uint16_t u = __atomic_load_n(&g_z.until[idx], __ATOMIC_RELAXED);
        o2n_zheat_back(&l, &u, now);
        __atomic_store_n(&g_z.heat[idx], l, __ATOMIC_RELAXED);
        __atomic_store_n(&g_z.until[idx], u, __ATOMIC_RELAXED);
    }
    __atomic_fetch_or(&g_z.hot[idx / 64u], 1ull << (idx % 64u), __ATOMIC_RELEASE);
}

/* A chunk came back. More than ZRAM_RATE_MAX of them in a second stop the
   compression for a while: twice as long as before if it was still stopped. */
static void rate_note(u64 now) {
    const bool new_second = armTicksToNs(now - g_z.win_t) >= 1000000000ull;
    if (new_second)
        g_z.win_t = now;
    const uint32_t n = new_second ? 1u : g_z.win_n + 1u;
    g_z.win_n = n;
    g_z.rate_max = n > g_z.rate_max ? n : g_z.rate_max;
    if (n != ZRAM_RATE_MAX + 1u)
        return;
    const bool stopped = now < __atomic_load_n(&g_z.hold_until, __ATOMIC_RELAXED);
    const u64 hold = stopped ? 2u * g_z.hold_ns : ZRAM_HOLD_MIN_NS;
    g_z.hold_ns = hold < ZRAM_HOLD_MAX_NS ? hold : ZRAM_HOLD_MAX_NS;
    g_z.holds++;
    __atomic_store_n(&g_z.hold_until, now + armNsToTicks(g_z.hold_ns), __ATOMIC_RELEASE);
}

static void back_done(uint64_t idx, uint32_t r, uint64_t chunk, u64 t0, u64 t1) {
    store_free(r);
    skip_set(idx);
    __atomic_fetch_sub(&g_z.now, 1u, __ATOMIC_RELAXED);
    g_z.back++;
    uint64_t bit = 1ull << (idx % 64u);
    if ((g_z.was[idx / 64u] & bit) != 0u) {
        g_z.again++;
        hot_again(idx);
    }
    g_z.was[idx / 64u] |= bit;
    __atomic_store_n(&g_o2n_commit.zrec[idx], 0u, __ATOMIC_RELEASE);
    u64 t2 = armGetSystemTick();
    rate_note(t2);
    u64 tid = 0u;
    (void)svcGetThreadId(&tid, CUR_THREAD_HANDLE);
    g_recent[g_nrecent++ % RECENT] = (ZRecent){chunk, t1, t2, tid};
    uint64_t ns = armTicksToNs(t2 - t0);
    __atomic_fetch_add(&g_z.back_ns_total, ns, __ATOMIC_RELAXED);
    if (ns > g_z.back_ns_max)
        g_z.back_ns_max = ns;
}

/* Maps memory at `at`; when there is none, up to O2N_COMMIT_OOM_TRIES full waits
   for a reclaim pass. */
static uint32_t map_waiting(uint64_t at, uint64_t size) {
    uint32_t waits = 0u;
    uint32_t rc = o2n_commit_svc_map(at, size);
    while (o2n_commit_rc_waits(rc) && waits < O2N_COMMIT_OOM_TRIES) {
        waits += o2n_commit_oom_wait(&g_o2n_commit);
        rc = o2n_commit_svc_map(at, size);
    }
    return rc;
}

/* The chunk's data stays in the store: the record it had, and rc for the entry. */
static uint32_t stays_packed(uint64_t idx, uint32_t r, uint64_t *counter, uint32_t rc) {
    __atomic_store_n(&g_o2n_commit.zrec[idx], r, __ATOMIC_RELEASE);
    ++*counter;
    return rc;
}

static uint32_t fault_alias(uint64_t idx, uint32_t r, uint64_t chunk,
                            uint64_t size, const uint8_t *b, u64 t0) {
    const uint64_t at = o2n_heap_b(chunk);
    uint32_t rc = map_waiting(at, size);
    if (rc != 0u)
        return stays_packed(idx, r, &g_z.failed, rc);

    /* Filled at its second address first: the game must not see it half done. */
    const u64 filling = armGetSystemTick();
    const uint32_t n = (uint32_t)b[0] | ((uint32_t)b[1] << 8);
    if (o2n_lz4_decompress(b + 2, n, (uint8_t *)(uintptr_t)at, (size_t)size) != (long)size) {
        (void)o2n_commit_svc_unmap(at, size);
        return stays_packed(idx, r, &g_z.bad, 0xdeadu);
    }
    rc = o2n_heap_show(chunk, size);
    if (rc != 0u) {
        (void)o2n_commit_svc_unmap(at, size);
        return stays_packed(idx, r, &g_z.failed, rc);
    }
    back_done(idx, r, chunk, t0, filling);
    return 0u;
}

/* Before an SVC that names addr: its chunk has its data. A read of it brings
   that back through the exception entry. */
static uint32_t zin(uint64_t addr) {
    const O2nCommit *c = &g_o2n_commit;
    const uint32_t *rec = &c->zrec[(addr - c->base) >> c->shift];
    for (uint32_t left = 20000u; left > 0u; left--) {
        const uint32_t r = __atomic_load_n(rec, __ATOMIC_ACQUIRE);
        if (r == 0u)
            return 0u;
        if (r == O2N_ZREC_BUSY)
            svcSleepThread(100000); /* another thread is at it */
        else
            (void)*(const volatile uint8_t *)(uintptr_t)addr;
    }
    return O2N_COMMIT_RC_LIMIT;
}

static void zdrop(uint64_t idx) {
    O2nCommit *c = &g_o2n_commit;
    for (;;) {
        uint32_t r = __atomic_load_n(&c->zrec[idx], __ATOMIC_ACQUIRE);
        if (r == 0u)
            return;
        if (r == O2N_ZREC_PROBE) {
            uint32_t exp = O2N_ZREC_PROBE;
            if (__atomic_compare_exchange_n(&c->zrec[idx], &exp, 0u, false,
                                            __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                __atomic_fetch_sub(&g_z.probing, 1u, __ATOMIC_RELAXED);
                return;
            }
            continue;
        }
        if (r != O2N_ZREC_BUSY) {
            uint32_t exp = r;
            if (__atomic_compare_exchange_n(&c->zrec[idx], &exp, O2N_ZREC_BUSY, false,
                                            __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                store_free(r);
                __atomic_fetch_sub(&g_z.now, 1u, __ATOMIC_RELAXED);
                __atomic_store_n(&c->zrec[idx], 0u, __ATOMIC_RELEASE);
                return;
            }
            continue;
        }
        svcSleepThread(100000);
    }
}

static uint32_t pack(uint64_t idx) {
    uint64_t size = 1ull << g_o2n_commit.shift;
    size_t n = o2n_lz4_compress(g_z.buf, (size_t)size, g_z.out + 2, CAP(size), g_z.tab);
    if (n == 0u) {
        keep_out(idx);
        g_z.small++;
        return 0u;
    }
    g_z.out[0] = (uint8_t)(n & 0xFFu);
    g_z.out[1] = (uint8_t)((n >> 8) & 0xFFu);
    uint32_t pages = (uint32_t)((n + 2u + PAGE - 1u) / PAGE);
    uint32_t p = store_alloc(pages);
    if (p == UINT32_MAX) {
        g_z.full++;
        return 0u;
    }
    if (o2n_commit_svc_map(g_z.store + (uint64_t)p * PAGE, (uint64_t)pages * PAGE) != 0u) {
        pages_clear(p, pages);
        g_z.failed++;
        return 0u;
    }
    __atomic_fetch_add(&g_z.store_pages, pages, __ATOMIC_RELAXED);
    memcpy(store_at(p + 1u), g_z.out, n + 2u);
    return p + 1u;
}

/* One range that somebody named; of those the gate knows the widest is kept,
   for the log. */
static void named_fn(void *ctx, uint64_t addr, uint64_t size) {
    Named *n = (Named *)ctx;
    const bool meets = size != 0u && addr < n->hi && addr + size > n->lo;
    n->hit = n->hit || meets;
    if (meets && n->gate && n->size <= size) {
        n->size = size;
        n->at = addr;
        o2n_gate_inflight_namer(&n->who);
    }
}

/* Whether the chunk may leave now, with its record busy: mapped, in no SVC in
   flight, not the GPU's, and plain memory. */
static bool may_take(uint64_t addr, uint64_t size, uint64_t idx) {
    const O2nCommit *c = &g_o2n_commit;
    const uint64_t word = __atomic_load_n(&c->bitmap[idx / 64u], __ATOMIC_ACQUIRE);
    if ((word >> (idx % 64u) & 1u) == 0u)
        return false;

    Named n = {.lo = addr, .hi = addr + size, .gate = true};
    const bool listed = o2n_gate_inflight(named_fn, &n);
    if (!listed) { /* one could not be read: it may name this chunk */
        g_z.unread_why |= o2n_gate_inflight_why();
        g_z.unread_now++;
    } else if (n.hit) {
        skip_set(idx);
        g_z.named_now++;
        if (g_z.wide_size <= n.size) {
            g_z.wide = n.who;
            g_z.wide_size = n.size;
            g_z.wide_at = n.at;
        }
    }
    if (!listed || n.hit) {
        g_z.named++;
        return false;
    }

    bool pool = false;
    const bool held = o2n_nvn_gpu_held(addr, size, &pool);
    if (held || !o2n_reclaim_ops()->plain(addr, size)) {
        g_z.held++;
        keep_out(idx);
        return false;
    }
    if (pool)
        g_z.pool_ok++;
    return true;
}

static uint64_t squeeze_undo(uint64_t addr, uint64_t size, uint64_t idx) {
    (void)o2n_heap_reshow(addr, size);
    __atomic_store_n(&g_o2n_commit.zrec[idx], 0u, __ATOMIC_RELEASE);
    return 0u;
}

static uint64_t pattern(uint64_t i) {
    return (i % 61u) * 0x0101010101010101ull;
}

bool o2n_zram_may_give(bool urgent) {
    return urgent || armGetSystemTick() >= __atomic_load_n(&g_z.hold_until, __ATOMIC_ACQUIRE);
}

uint32_t o2n_zram_fault(uint64_t idx) {
    O2nCommit *c = &g_o2n_commit;
    touched_check();
    uint32_t r = __atomic_load_n(&c->zrec[idx], __ATOMIC_ACQUIRE);
    if (r == 0u)
        return 0u;
    if (r == O2N_ZREC_BUSY)
        return 1u;
    uint32_t exp = r;
    if (!__atomic_compare_exchange_n(&c->zrec[idx], &exp, O2N_ZREC_BUSY, false,
                                     __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return 0u;

    u64 t0 = armGetSystemTick();
    uint64_t size = 1ull << c->shift;
    uint64_t chunk = c->base + (idx << c->shift);

    if (r == O2N_ZREC_PROBE) { /* its data never left */
        const uint32_t rc = o2n_heap_reshow(chunk, size);
        if (rc) {
            __atomic_store_n(&c->zrec[idx], O2N_ZREC_PROBE, __ATOMIC_RELEASE);
            return rc;
        }
        uint64_t *const was = &g_z.was[idx / 64u];
        const uint64_t bit = 1ull << (idx % 64u);
        const bool again = (*was & bit) != 0u;
        skip_set(idx);
        if (again)
            hot_again(idx);
        *was |= bit;
        g_z.warm++;
        __atomic_fetch_sub(&g_z.probing, 1u, __ATOMIC_RELAXED);
        __atomic_store_n(&c->zrec[idx], 0u, __ATOMIC_RELEASE);
        return 0u;
    }

    const uint8_t *b = store_at(r);
    if (o2n_heap_inside(chunk, size))
        return fault_alias(idx, r, chunk, size, b, t0);

    const uint32_t n = (uint32_t)b[0] | ((uint32_t)b[1] << 8);
    if (o2n_lz4_decompress(b + 2, n, g_z.ibuf, (size_t)size) != (long)size)
        return stays_packed(idx, r, &g_z.bad, 0xdeadu);
    /* Page by page, each filled at once. */
    const u64 filling = armGetSystemTick();
    for (uint64_t at = chunk, from = 0; from < size; at += PAGE, from += PAGE) {
        const uint32_t rc = map_waiting(at, PAGE);
        if (rc) { /* some pages are there: the record stays busy, and the entry gives up */
            g_z.failed++;
            return rc;
        }
        memcpy((void *)(uintptr_t)at, &g_z.ibuf[from], PAGE);
    }
    back_done(idx, r, chunk, t0, filling);
    return 0u;
}

void o2n_zram_back_totals(uint64_t *n, uint64_t *ns) {
    *n = __atomic_load_n(&g_z.back, __ATOMIC_RELAXED);
    *ns = __atomic_load_n(&g_z.back_ns_total, __ATOMIC_RELAXED);
}

bool o2n_zram_on(void) {
    return g_z.on;
}

void o2n_zram_set_hot_backoff(bool on) {
    g_z.backoff = on;
}

bool o2n_zram_hot_backoff(void) {
    return g_z.heat != NULL;
}

bool o2n_zram_candidate(uint64_t idx) {
    return __atomic_load_n(&g_o2n_commit.zrec[idx], __ATOMIC_ACQUIRE) == 0u &&
           (__atomic_load_n(&g_z.skip[idx / 64u], __ATOMIC_RELAXED) & (1ull << (idx % 64u))) == 0u;
}

uint32_t o2n_zram_prepare(uint64_t addr) {
    O2nCommit *c = &g_o2n_commit;
    uint64_t size = 1ull << c->shift;
    uint64_t idx = (addr - c->base) >> c->shift;
    if (!o2n_reclaim_ops()->plain(addr, size) ||
        o2n_safe_copy(g_z.buf, (const void *)(uintptr_t)addr, (size_t)size) != 0) {
        keep_out(idx);
        g_z.unread++;
        return 0u;
    }
    return pack(idx);
}

/* The chunk stays as it is, and its packed copy goes. */
static uint64_t leave_live(uint64_t idx, uint32_t rec) {
    __atomic_store_n(&g_o2n_commit.zrec[idx], 0u, __ATOMIC_RELEASE);
    store_free(rec);
    return 0u;
}

uint64_t o2n_zram_commit_live(uint64_t addr, uint32_t rec) {
    if (!rec)
        return 0u;
    O2nCommit *c = &g_o2n_commit;
    uint64_t size = 1ull << c->shift;
    uint64_t idx = (addr - c->base) >> c->shift;
    uint32_t none = 0u;
    if (o2n_commit_has_holes(c, addr) ||
        !__atomic_compare_exchange_n(&c->zrec[idx], &none, O2N_ZREC_BUSY, false,
                                     __ATOMIC_SEQ_CST, __ATOMIC_ACQUIRE)) {
        store_free(rec);
        return 0u;
    }
    /* Busy is seen by every thread before the SVCs in flight are looked at: one
       that names the chunk later waits in zin. */
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (!may_take(addr, size, idx))
        return leave_live(idx, rec);
    uint32_t rc = 0u;
    uint64_t b = o2n_heap_take(addr, size, &rc);
    if (!b) {
        (void)leave_live(idx, rec);
        keep_out(idx);
        g_z.held++;
        return 0u;
    }
    const uint8_t *st = store_at(rec);
    uint32_t n = (uint32_t)st[0] | ((uint32_t)st[1] << 8);
    if (o2n_lz4_decompress(st + 2, n, g_z.buf, (size_t)size) != (long)size ||
        memcmp(g_z.buf, (const void *)(uintptr_t)b, (size_t)size) != 0) {
        (void)o2n_heap_reshow(addr, size);
        g_z.changed++; /* written since it was packed */
        (void)leave_live(idx, rec);
        skip_set(idx);
        return 0u;
    }
    if (o2n_commit_svc_unmap(b, size) != 0u) {
        (void)o2n_heap_reshow(addr, size);
        g_z.failed++;
        return leave_live(idx, rec);
    }
    uint64_t saved = size - (uint64_t)rec_pages(rec) * PAGE;
    __atomic_store_n(&c->zrec[idx], rec, __ATOMIC_RELEASE);
    __atomic_fetch_add(&g_z.now, 1u, __ATOMIC_RELAXED);
    g_z.made++;
    g_z.live++;
    g_z.saved += saved;
    return saved;
}

bool o2n_zram_in_store(uint64_t addr, uint64_t size) {
    return g_z.store != 0u && addr < g_z.store + O2N_ZRAM_STORE_SIZE &&
           addr + size > g_z.store;
}

uint64_t o2n_zram_squeeze(uint64_t addr, bool fresh) {
    O2nCommit *c = &g_o2n_commit;
    uint64_t size = 1ull << c->shift;
    uint64_t idx = (addr - c->base) >> c->shift;
    if (o2n_commit_has_holes(c, addr))
        return 0u;
    bool probe = false;
    uint64_t b = 0u;
    if (fresh) {
        uint32_t exp = 0u;
        if (__atomic_compare_exchange_n(&c->zrec[idx], &exp, O2N_ZREC_BUSY, false,
                                        __ATOMIC_SEQ_CST, __ATOMIC_ACQUIRE)) {
            __atomic_thread_fence(__ATOMIC_SEQ_CST);
            if (!may_take(addr, size, idx)) {
                __atomic_store_n(&c->zrec[idx], 0u, __ATOMIC_RELEASE);
                return 0u;
            }
            uint32_t rc = 0u;
            b = o2n_heap_take(addr, size, &rc);
            if (!b) {
                __atomic_store_n(&c->zrec[idx], 0u, __ATOMIC_RELEASE);
                keep_out(idx);
                g_z.held++;
                return 0u;
            }
        }
    }
    if (!b) {
        uint32_t exp = O2N_ZREC_PROBE;
        if (!__atomic_compare_exchange_n(&c->zrec[idx], &exp, O2N_ZREC_BUSY, false,
                                         __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            return 0u;
        probe = true;
        __atomic_fetch_sub(&g_z.probing, 1u, __ATOMIC_RELAXED);
        b = o2n_heap_b(addr);
    }

    memcpy(g_z.buf, (const void *)(uintptr_t)b, (size_t)size);
    size_t n = o2n_lz4_compress(g_z.buf, (size_t)size, g_z.out + 2, CAP(size), g_z.tab);
    if (n == 0u) {
        g_z.small++;
        keep_out(idx);
        return squeeze_undo(addr, size, idx);
    }
    g_z.out[0] = (uint8_t)(n & 0xFFu);
    g_z.out[1] = (uint8_t)((n >> 8) & 0xFFu);
    uint32_t pages = (uint32_t)((n + 2u + PAGE - 1u) / PAGE);

    /* The pages it goes to: of the reserve, which is always mapped, as memory
       may be short just now; or else of the store, which must be mapped. */
    uint32_t q = reserve_alloc(pages);
    const bool from_store = q == UINT32_MAX;
    uint32_t p = from_store ? store_alloc(pages) : q;
    if (p == UINT32_MAX) {
        g_z.full++;
        return squeeze_undo(addr, size, idx);
    }
    const uint64_t to = g_z.store + (uint64_t)p * PAGE, to_size = (uint64_t)pages * PAGE;
    bool gone = !from_store || o2n_commit_svc_map(to, to_size) == 0u;
    if (gone && o2n_commit_svc_unmap(b, size) != 0u) {
        gone = false;
        if (from_store)
            (void)o2n_commit_svc_unmap(to, to_size);
    }
    if (!gone) {
        g_z.failed++;
        pages_clear(p, pages);
        return squeeze_undo(addr, size, idx);
    }

    if (!from_store) { /* the chunk's memory is free now: enough to leave the reserve */
        uint32_t rp = store_alloc(pages);
        if (rp != UINT32_MAX) {
            if (o2n_commit_svc_map(g_z.store + (uint64_t)rp * PAGE, (uint64_t)pages * PAGE) == 0u) {
                pages_clear(q, pages);
                p = rp;
                q = UINT32_MAX;
            } else {
                pages_clear(rp, pages);
            }
        }
        if (q != UINT32_MAX) {
            g_res[q - (g_z.npages - ZRAM_RESERVE_PAGES)] = idx + 1u;
            g_z.reserved++;
        }
    }

    __atomic_fetch_add(&g_z.store_pages, pages, __ATOMIC_RELAXED);
    memcpy(store_at(p + 1u), g_z.out, n + 2u);
    uint64_t saved = size - (uint64_t)pages * PAGE;
    __atomic_store_n(&c->zrec[idx], p + 1u, __ATOMIC_RELEASE);
    __atomic_fetch_add(&g_z.now, 1u, __ATOMIC_RELAXED);
    g_z.made++;
    g_z.squeezed++;
    o2n_commit_oom_freed(c);
    if (probe)
        g_z.cold++;
    g_z.saved += saved;
    return saved;
}

void o2n_zram_reserve_tidy(void) {
    if (!g_z.on)
        return;
    O2nCommit *c = &g_o2n_commit;
    uint32_t base = g_z.npages - ZRAM_RESERVE_PAGES;
    for (uint32_t k = 0; k < ZRAM_RESERVE_PAGES; k++) {
        if (!g_res[k])
            continue;
        uint64_t idx = g_res[k] - 1u;
        uint32_t rec = base + k + 1u;
        uint32_t exp = rec;
        if (!__atomic_compare_exchange_n(&c->zrec[idx], &exp, O2N_ZREC_BUSY, false,
                                         __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            if (exp != O2N_ZREC_BUSY)
                g_res[k] = 0u;
            continue;
        }
        uint32_t n = rec_pages(rec);
        uint32_t p = store_alloc(n);
        if (p == UINT32_MAX ||
            o2n_commit_svc_map(g_z.store + (uint64_t)p * PAGE, (uint64_t)n * PAGE) != 0u) {
            if (p != UINT32_MAX)
                pages_clear(p, n);
            __atomic_store_n(&c->zrec[idx], rec, __ATOMIC_RELEASE);
            return;
        }
        memcpy(store_at(p + 1u), store_at(rec), (size_t)n * PAGE);
        __atomic_store_n(&c->zrec[idx], p + 1u, __ATOMIC_RELEASE);
        pages_clear(base + k, n);
        g_res[k] = 0u;
        g_z.tidied++;
    }
}

bool o2n_zram_probe(uint64_t addr) {
    if (g_probe_n >= PROBE_MAX)
        return false;
    O2nCommit *c = &g_o2n_commit;
    if (o2n_commit_has_holes(c, addr))
        return false;
    uint64_t size = 1ull << c->shift;
    uint64_t idx = (addr - c->base) >> c->shift;
    uint32_t exp = 0u;
    if (!__atomic_compare_exchange_n(&c->zrec[idx], &exp, O2N_ZREC_BUSY, false,
                                     __ATOMIC_SEQ_CST, __ATOMIC_ACQUIRE))
        return false;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (may_take(addr, size, idx)) {
        uint32_t rc = 0u;
        if (o2n_heap_take(addr, size, &rc)) {
            uint32_t tail = (g_probe_head + g_probe_n) % PROBE_MAX;
            g_probe[tail].addr = addr;
            g_probe[tail].t = armGetSystemTick();
            g_probe_n++;
            __atomic_fetch_add(&g_z.probing, 1u, __ATOMIC_RELAXED);
            g_z.probed++;
            __atomic_store_n(&c->zrec[idx], O2N_ZREC_PROBE, __ATOMIC_RELEASE);
            return true;
        }
        keep_out(idx);
        g_z.held++;
    }
    __atomic_store_n(&c->zrec[idx], 0u, __ATOMIC_RELEASE);
    return false;
}

uint32_t o2n_zram_cold(uint64_t *addrs, uint32_t max, uint64_t min_age_ns) {
    u64 now = armGetSystemTick();
    O2nCommit *c = &g_o2n_commit;
    uint32_t k = 0u;
    while (g_probe_n > 0u && k < max &&
           armTicksToNs(now - g_probe[g_probe_head].t) >= min_age_ns) {
        uint64_t addr = g_probe[g_probe_head].addr;
        g_probe_head = (g_probe_head + 1u) % PROBE_MAX;
        g_probe_n--;
        uint64_t idx = (addr - c->base) >> c->shift;
        if (__atomic_load_n(&c->zrec[idx], __ATOMIC_ACQUIRE) == O2N_ZREC_PROBE)
            addrs[k++] = addr;
    }
    return k;
}

bool o2n_zram_copy_cold(uint64_t addr) {
    O2nCommit *c = &g_o2n_commit;
    uint64_t size = 1ull << c->shift;
    uint64_t idx = (addr - c->base) >> c->shift;
    uint32_t exp = O2N_ZREC_PROBE;
    if (!__atomic_compare_exchange_n(&c->zrec[idx], &exp, O2N_ZREC_BUSY, false,
                                     __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return false;
    memcpy(g_z.buf, (const void *)(uintptr_t)o2n_heap_b(addr), (size_t)size);
    __atomic_store_n(&c->zrec[idx], O2N_ZREC_PROBE, __ATOMIC_RELEASE);
    return true;
}

uint32_t o2n_zram_pack_copied(uint64_t addr) {
    O2nCommit *c = &g_o2n_commit;
    return pack((addr - c->base) >> c->shift);
}

uint64_t o2n_zram_evict(uint64_t addr, uint32_t rec) {
    O2nCommit *c = &g_o2n_commit;
    uint64_t size = 1ull << c->shift;
    uint64_t idx = (addr - c->base) >> c->shift;
    uint32_t exp = O2N_ZREC_PROBE;
    if (!__atomic_compare_exchange_n(&c->zrec[idx], &exp, O2N_ZREC_BUSY, false,
                                     __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        o2n_zram_forget(rec);
        return 0u;
    }
    __atomic_fetch_sub(&g_z.probing, 1u, __ATOMIC_RELAXED);
    if (!rec || o2n_commit_svc_unmap(o2n_heap_b(addr), size) != 0u) {
        if (rec)
            g_z.failed++;
        o2n_zram_forget(rec);
        (void)o2n_heap_reshow(addr, size);
        __atomic_store_n(&c->zrec[idx], 0u, __ATOMIC_RELEASE);
        return 0u;
    }
    uint64_t saved = size - (uint64_t)rec_pages(rec) * PAGE;
    __atomic_store_n(&c->zrec[idx], rec, __ATOMIC_RELEASE);
    __atomic_fetch_add(&g_z.now, 1u, __ATOMIC_RELAXED);
    g_z.made++;
    g_z.cold++;
    g_z.saved += saved;
    return saved;
}

uint32_t o2n_zram_probing(void) {
    return __atomic_load_n(&g_z.probing, __ATOMIC_RELAXED);
}

void o2n_zram_forget(uint32_t rec) {
    if (rec != 0u)
        store_free(rec);
}

uint64_t o2n_zram_commit(uint64_t addr, uint32_t rec, const O2nReclaimOps *ops) {
    if (!rec)
        return 0u;
    O2nCommit *c = &g_o2n_commit;
    uint64_t size = 1ull << c->shift;
    uint64_t idx = (addr - c->base) >> c->shift;
    if (__atomic_load_n(&c->zrec[idx], __ATOMIC_ACQUIRE) != 0u ||
        o2n_commit_has_holes(c, addr) ||
        !ops->plain(addr, size) ||
        ops->protect(addr, size, false) != 0u) {
        store_free(rec);
        return 0u;
    }
    const uint8_t *st = store_at(rec);
    uint32_t n = (uint32_t)st[0] | ((uint32_t)st[1] << 8);
    if (o2n_lz4_decompress(st + 2, n, g_z.buf, (size_t)size) != (long)size ||
        memcmp(g_z.buf, (const void *)(uintptr_t)addr, (size_t)size) != 0) {
        (void)ops->protect(addr, size, true);
        g_z.changed++; /* written since it was packed */
        skip_set(idx);
        store_free(rec);
        return 0u;
    }
    __atomic_store_n(&c->zrec[idx], O2N_ZREC_BUSY, __ATOMIC_RELEASE); /* the game is paused */
    if (ops->unmap(addr, size) != 0u) {
        __atomic_store_n(&c->zrec[idx], 0u, __ATOMIC_RELEASE);
        (void)ops->protect(addr, size, true);
        store_free(rec);
        g_z.failed++;
        return 0u;
    }
    uint64_t saved = size - (uint64_t)rec_pages(rec) * PAGE;
    __atomic_store_n(&c->zrec[idx], rec, __ATOMIC_RELEASE);
    __atomic_fetch_add(&g_z.now, 1u, __ATOMIC_RELAXED);
    g_z.made++;
    g_z.saved += saved;
    return saved;
}

void o2n_zram_log_recent(uint64_t now) {
    if (g_z.on)
        touched_check();
    uint32_t count = g_nrecent < 8u ? g_nrecent : 8u;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t k = (g_nrecent - 1u - i) % RECENT;
        const ZRecent *r = &g_recent[k];
        O2N_ERR("RAM compression: chunk 0x%lx came back on thread %lu, its pages mapped and filled from %lu us to %lu us before the crash",
                (unsigned long)r->chunk, (unsigned long)r->tid,
                (unsigned long)(armTicksToNs(now - r->t0) / 1000ull),
                (unsigned long)(armTicksToNs(now - r->t1) / 1000ull));
    }
}

/* Whether a hot chunk may be packed again: its laps are over, or cannot be
   right; one that waits for memory does not wait for the long ones. */
static bool out_no_more(uint16_t until, uint16_t now, bool waiting) {
    const uint16_t left = (uint16_t)(until - now);
    if (!o2n_zheat_out(until, now) || left > o2n_zheat_laps(O2N_ZHEAT_MAX))
        return true;
    return waiting && left > ZRAM_HOT_LAPS;
}

void o2n_zram_lap(bool waiting) {
    uint64_t chunks = g_o2n_commit.cap >> g_o2n_commit.shift;
    size_t words = (size_t)((chunks + 63u) / 64u);
    uint64_t lap = __atomic_add_fetch(&g_z.laps, 1u, __ATOMIC_RELAXED);
    if (g_z.heat) {
        uint16_t now = (uint16_t)lap;
        for (size_t k = 0; k < words; k++) {
            uint64_t h = __atomic_load_n(&g_z.hot[k], __ATOMIC_ACQUIRE);
            uint64_t clear = 0u;
            uint64_t rem = h;
            while (rem) {
                int b = __builtin_ctzll(rem);
                rem &= rem - 1u;
                uint64_t idx = (uint64_t)k * 64u + (uint64_t)b;
                if (idx >= chunks)
                    break;
                if (out_no_more(__atomic_load_n(&g_z.until[idx], __ATOMIC_RELAXED), now, waiting))
                    clear |= 1ull << b;
            }
            if (clear) {
                __atomic_fetch_and(&g_z.hot[k], ~clear, __ATOMIC_ACQ_REL);
                uint64_t reset = 0u;
                rem = clear;
                while (rem) {
                    int b = __builtin_ctzll(rem);
                    rem &= rem - 1u;
                    uint64_t idx = (uint64_t)k * 64u + (uint64_t)b;
                    /* One that came back meanwhile stays hot. */
                    if (!out_no_more(__atomic_load_n(&g_z.until[idx], __ATOMIC_RELAXED), now,
                                     waiting))
                        reset |= 1ull << b;
                }
                if (reset)
                    __atomic_fetch_or(&g_z.hot[k], reset, __ATOMIC_RELEASE);
            }
            uint64_t cur = __atomic_load_n(&g_z.hot[k], __ATOMIC_ACQUIRE);
            __atomic_store_n(&g_z.skip[k], cur, __ATOMIC_RELAXED);
        }
    } else {
        if (lap % ZRAM_HOT_LAPS == 0u) {
            for (size_t k = 0; k < words; k++)
                __atomic_store_n(&g_z.hot[k], 0u, __ATOMIC_RELEASE);
        }
        for (size_t k = 0; k < words; k++) {
            uint64_t cur = __atomic_load_n(&g_z.hot[k], __ATOMIC_ACQUIRE);
            __atomic_store_n(&g_z.skip[k], cur, __ATOMIC_RELAXED);
        }
    }
}

bool o2n_zram_start(void) {
    O2nCommit *c = &g_o2n_commit;
    if (!c->enabled || !g_o2n_gate.lazy_side || c->shift > 16u || !o2n_commit_safe_reads()) {
        O2N_ERR("RAM compression: off (needs lazy memory with its side range, chunks of at most 64 KiB and the safe copy)");
        return false;
    }
    uint64_t side = g_o2n_gate.lazy_side;
    uint64_t base = side - O2N_ZRAM_STORE_SIZE;
    MemoryInfo mi;
    u32 pi = 0;
    if (base <= g_o2n_gate.lazy_alias ||
        R_FAILED(svcQueryMemory(&mi, &pi, base)) ||
        mi.type != MemType_Unmapped || mi.addr + mi.size < side) {
        O2N_ERR("RAM compression: off (the addresses below the side range, where its store goes, are taken)");
        return false;
    }

    uint64_t size = 1ull << c->shift;
    uint64_t chunks = c->cap >> c->shift;
    size_t cwords = (size_t)((chunks + 63u) / 64u);
    g_z.npages = (uint32_t)(O2N_ZRAM_STORE_SIZE / PAGE);
    size_t pwords = (size_t)((g_z.npages + 63u) / 64u);

    uint32_t *zrec = calloc((size_t)chunks, sizeof(*zrec));
    g_z.skip = calloc(cwords, sizeof(*g_z.skip));
    g_z.was = calloc(cwords, sizeof(*g_z.was));
    g_z.hot = calloc(cwords, sizeof(*g_z.hot));
    if (g_z.backoff) {
        g_z.heat = calloc((size_t)chunks, sizeof(*g_z.heat));
        g_z.until = calloc((size_t)chunks, sizeof(*g_z.until));
        if (!g_z.heat || !g_z.until) {
            size_t kb = (size_t)(chunks * (sizeof(*g_z.heat) + sizeof(*g_z.until))) >> 10;
            O2N_ERR("RAM compression: no memory for the backoff's %lu KiB; zram_hot_backoff off",
                    (unsigned long)kb);
            free(g_z.until);
            g_z.until = NULL;
            free(g_z.heat);
            g_z.heat = NULL; /* this one says whether the backoff is on */
        }
    }
    g_z.pages = calloc(pwords, sizeof(*g_z.pages));
    g_z.buf = malloc((size_t)size);
    g_z.ibuf = o2n_heap_alias_on() ? NULL : malloc((size_t)size);
    g_z.out = malloc((size_t)size + 16u);
    g_z.tab = malloc(sizeof(*g_z.tab) << O2N_LZ4_HASH_LOG);
    uint8_t *stack = memalign(16, ZSTACK); /* the exception entry calls C on it */

    virtmemLock();
    VirtmemReservation *res = virtmemAddReservation((void *)(uintptr_t)base, O2N_ZRAM_STORE_SIZE);
    virtmemUnlock();

    if (!zrec || !g_z.skip || !g_z.was || !g_z.hot || !g_z.pages || !g_z.buf ||
        (!o2n_heap_alias_on() && !g_z.ibuf) || !g_z.out || !g_z.tab || !stack || !res) {
        O2N_ERR("RAM compression: off (no memory for its bookkeeping, or the store's range could not be reserved)");
        return false;
    }

    g_z.store = base;
    uint32_t rbase = g_z.npages - ZRAM_RESERVE_PAGES;
    uint32_t rrc = o2n_commit_svc_map(base + (uint64_t)rbase * PAGE,
                                      (uint64_t)ZRAM_RESERVE_PAGES * PAGE);
    if (rrc != 0u) {
        O2N_ERR("RAM compression: off (no memory for the part of its store that is always mapped: 0x%x)", rrc);
        return false;
    }

    g_o2n_zstack_top = (uint64_t)(uintptr_t)(stack + ZSTACK);
    c->zin = zin;
    c->zdrop = zdrop;
    __atomic_store_n(&c->zrec, zrec, __ATOMIC_RELEASE);
    g_z.on = true;

    size_t book = (size_t)chunks * sizeof(*zrec) + 3u * cwords * sizeof(uint64_t) +
                  pwords * sizeof(uint64_t) + (size_t)size + (g_z.ibuf ? (size_t)size : 0u) +
                  (size_t)size + 16u + (sizeof(uint16_t) << O2N_LZ4_HASH_LOG) + ZSTACK;
    if (g_z.heat)
        book += (size_t)chunks * (sizeof(*g_z.heat) + sizeof(*g_z.until));
    O2N_INFO("RAM compression: on; store 0x%lx+0x%lx, %lu KiB of bookkeeping",
             (unsigned long)base, (unsigned long)O2N_ZRAM_STORE_SIZE,
             (unsigned long)(book >> 10));
    return true;
}

/* What the boot check of the exception entry found. */
typedef struct {
    uint64_t given;   /* bytes the first commit gave back */
    uint32_t state;   /* memory type of the chunk right after it */
    uint64_t wrong;   /* words that came back different */
    uint64_t dirty;   /* bytes given back although the chunk was written: must be 0 */
    uint64_t settled; /* bytes given back once nothing wrote any more */
} ZramTrial;

static uint64_t squeeze_once(uint64_t addr) {
    return o2n_zram_commit(addr, o2n_zram_prepare(addr), o2n_reclaim_ops());
}

static void zram_trial(uint64_t addr, uint64_t size, ZramTrial *t) {
    volatile uint64_t *w = (volatile uint64_t *)(uintptr_t)addr;
    uint64_t words = size / sizeof(*w);
    for (uint64_t i = 0; i < words; i++)
        w[i] = pattern(i);

    t->given = squeeze_once(addr);
    MemoryInfo mi = {0};
    u32 pi = 0;
    (void)svcQueryMemory(&mi, &pi, addr);
    t->state = mi.type;
    for (uint64_t i = 0; i < words; i++)
        t->wrong += w[i] != pattern(i); /* the first read faults and restores the chunk */

    uint32_t rec = o2n_zram_prepare(addr);
    w[7] = 1u; /* lands after the copy was made, so the copy is stale */
    t->dirty = o2n_zram_commit(addr, rec, o2n_reclaim_ops());
    w[8] = 2u; /* the refused chunk has to stay mapped and writable */
    t->settled = squeeze_once(addr);
}

void o2n_zram_self_test(void) {
    O2nCommit *c = &g_o2n_commit;
    if (!g_z.on || c->limit != 0u) {
        O2N_INFO("RAM compression self-test: skipped (limit 0x%lx)", (unsigned long)c->limit);
        return;
    }
    uint64_t size = 1ull << c->shift;
    uint64_t addr = c->base;
    o2n_summary_write("Stopped in the RAM compression self-test at boot (a read of a compressed chunk did not resume). See last.log.");
    O2N_INFO("RAM compression self-test: on 0x%lx (if the log ends here, the exception entry does not bring a compressed chunk back)",
             (unsigned long)addr);
    o2n_logfile_pump();

    /* The region is one chunk long for the test and empty again after it. */
    ZramTrial t = {0};
    __atomic_store_n(&c->limit, size, __ATOMIC_RELEASE);
    bool backed = o2n_commit_range(c, addr, size) == 0;
    if (backed)
        zram_trial(addr, size, &t);
    __atomic_store_n(&c->limit, 0u, __ATOMIC_RELEASE);
    (void)o2n_commit_release(c, o2n_heap_unmap);

    /* The fault path must have run exactly once, and the stale copy must have
       been refused because of the write, not for another reason. */
    bool ok = backed && t.given != 0u && t.state == MemType_Unmapped && t.wrong == 0u &&
              g_z.back == 1u && t.dirty == 0u && g_z.changed == 1u && t.settled != 0u &&
              g_z.now == 0u && g_z.store_pages == 0u;
    O2N_INFO("RAM compression self-test: given back %lu of %lu bytes (then state 0x%x), "
             "read back with %lu words wrong in %lu us; a write after the copy %s; "
             "released with %lu chunks and %lu store pages left -> %s",
             (unsigned long)t.given, (unsigned long)size, t.state,
             (unsigned long)t.wrong, (unsigned long)(g_z.back_ns_max / 1000ull),
             t.dirty ? "MISSED" : "caught",
             (unsigned long)g_z.now, (unsigned long)g_z.store_pages,
             ok ? "ok" : "FAILED");
    g_z.on = ok;

    /* The game's own numbers start from zero. */
    g_z.made = g_z.back = g_z.changed = g_z.saved = 0u;
    g_z.back_ns_max = g_z.back_ns_total = 0u;
    g_z.cursor = 0u;
    o2n_zram_lap(false);
    g_z.again = g_z.laps = g_z.touched = 0u;
    g_nrecent = 0u;
    g_z.seen_far = __atomic_load_n(&c->repeat_far, __ATOMIC_RELAXED);
    memset(g_z.was, 0, o2n_commit_bitmap_words(c->cap, c->shift) * sizeof(*g_z.was));
}

void o2n_zram_log_status(bool final) {
    if (!g_z.on || (!g_z.made && !g_z.unread && !final))
        return;
    uint64_t avg_us = g_z.back ? (g_z.back_ns_total / g_z.back / 1000ull) : 0u;
    O2N_INFO_LONG("RAM compression: %lu chunks compressed now in %lu KiB of store; "
                  "%lu made in all (%lu MiB saved at the time), %lu brought back "
                  "(%lu of them not for the first time; longest %lu us, %lu us on average; about %lu touched by another thread meanwhile); "
                  "%lu laps; left: %lu that do not compress, %lu not plain memory, %lu written meanwhile, %lu store full, %lu failed; "
                  "%lu copies bad; %lu given back without a pause (%lu named by SVCs, %lu held); %lu taken in NVN pools outside GPU blocks; "
                  "probation: %lu put on it, %lu came back warm, %lu given back cold, %u on it now; "
                  "restores at most %u a second, %u holds; squeezed for a thread waiting for memory %lu (%lu of them in the reserve, %lu moved out of it since)%s",
                  (unsigned long)g_z.now,
                  (unsigned long)(g_z.store_pages * (PAGE >> 10)),
                  (unsigned long)g_z.made,
                  (unsigned long)(g_z.saved >> 20),
                  (unsigned long)g_z.back,
                  (unsigned long)g_z.again,
                  (unsigned long)(g_z.back_ns_max / 1000ull),
                  (unsigned long)avg_us,
                  (unsigned long)g_z.touched,
                  (unsigned long)g_z.laps,
                  (unsigned long)g_z.small,
                  (unsigned long)g_z.unread,
                  (unsigned long)g_z.changed,
                  (unsigned long)g_z.full,
                  (unsigned long)g_z.failed,
                  (unsigned long)g_z.bad,
                  (unsigned long)g_z.live,
                  (unsigned long)g_z.named,
                  (unsigned long)g_z.held,
                  (unsigned long)g_z.pool_ok,
                  (unsigned long)g_z.probed,
                  (unsigned long)g_z.warm,
                  (unsigned long)g_z.cold,
                  __atomic_load_n(&g_z.probing, __ATOMIC_RELAXED),
                  g_z.rate_max,
                  g_z.holds,
                  (unsigned long)g_z.squeezed,
                  (unsigned long)g_z.reserved,
                  (unsigned long)g_z.tidied,
                  final ? "; final" : "");

    if (g_z.heat) {
        uint32_t by[O2N_ZHEAT_MAX + 1u] = {0};
        uint64_t chunks = g_o2n_commit.cap >> g_o2n_commit.shift;
        size_t words = (size_t)((chunks + 63u) / 64u);
        uint16_t now = (uint16_t)__atomic_load_n(&g_z.laps, __ATOMIC_RELAXED);
        for (size_t k = 0; k < words; k++) {
            uint64_t h = __atomic_load_n(&g_z.hot[k], __ATOMIC_ACQUIRE);
            while (h) {
                int b = __builtin_ctzll(h);
                h &= h - 1u;
                uint64_t idx = (uint64_t)k * 64u + (uint64_t)b;
                if (idx >= chunks)
                    break;
                if (!o2n_zheat_out(__atomic_load_n(&g_z.until[idx], __ATOMIC_RELAXED), now))
                    continue; /* its wait is over: free to be taken again */
                uint8_t l = __atomic_load_n(&g_z.heat[idx], __ATOMIC_RELAXED);
                if (l > O2N_ZHEAT_MAX)
                    l = O2N_ZHEAT_MAX;
                by[l]++;
            }
        }
        O2N_INFO("RAM compression: chunks out now by backoff level (0: never back again): 0 %u, 1 %u, 2 %u, 3 %u, 4 %u, 5 %u",
                 by[0], by[1], by[2], by[3], by[4], by[5]);
    }

    if (g_z.named_now || g_z.unread_now) {
        static const char *const k_kinds[5] = {
            "a range held for ldr:ro",
            "an argument",
            "the IPC message",
            "an IPC buffer",
            "the 256 KiB after a heap address in its message"
        };
        uint32_t taken = 0u, without = 0u;
        o2n_gate_inflight_slots(&taken, &without);
        uint32_t ki = g_z.wide.kind < 5u ? g_z.wide.kind : 1u;
        O2N_INFO_LONG("RAM compression: since the last line %lu chunks were not taken because an SVC in flight names them "
                      "(the widest: svc 0x%x of the thread with TLS 0x%lx, %s, [0x%lx, +0x%lx)) and %lu because the SVCs in flight could not be listed "
                      "(why 0x%x); in-flight slots taken %u of %u, %u threads without one",
                      (unsigned long)g_z.named_now,
                      g_z.wide.svc,
                      (unsigned long)g_z.wide.owner,
                      k_kinds[ki],
                      (unsigned long)g_z.wide_at,
                      (unsigned long)g_z.wide_size,
                      (unsigned long)g_z.unread_now,
                      g_z.unread_why,
                      taken, O2N_GATE_MAX_THREADS, without);
        g_z.named_now = 0u;
        g_z.unread_now = 0u;
        g_z.wide_at = 0u;
        g_z.wide_size = 0u;
        g_z.unread_why = 0u;
    }
}
