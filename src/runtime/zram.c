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
#define NO_PAGE UINT32_MAX
#define RC_BAD_COPY 0xdeadu /* for the entry: no kernel result */
#define ZSTACK 0x2000u
#define CAP(chunk) ((chunk) / 4u * 3u - 2u)
#define ZRAM_RESERVE_PAGES 64u
#define ZRAM_HOT_LAPS 8u
#define ZRAM_RATE_MAX 100u
#define ZRAM_HOLD_MIN_NS 2000000000ull
#define ZRAM_HOLD_MAX_NS 60000000000ull
#define ZRAM_BUSY_WAIT_NS 100000
#define RECENT 16u
#define PROBE_MAX 8192u

/* One chunk of the lazy heap. */
typedef struct {
    uint64_t idx;
    uint64_t at; /* the game's address of it */
    uint64_t size;
} Chunk;

/* A chunk that came back: by which thread, and when it was filled. */
typedef struct {
    uint64_t chunk;
    u64 t0;
    u64 t1;
    u64 tid;
} Return;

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
    Named widest; /* of the ranges that calls in flight named */
    uint32_t unread_why;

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

/* The last returns, for a crash report; n counts all of them. */
static struct {
    Return last[RECENT];
    uint32_t n;
} g_returns;

/* Whose record starts at each page of the reserve: the chunk's index + 1. */
static uint64_t g_res[ZRAM_RESERVE_PAGES];

/* The chunks put on probation, the oldest at head. */
static struct {
    struct {
        uint64_t addr;
        u64 t; /* since when */
    } at[PROBE_MAX];
    uint32_t head;
    uint32_t n;
} g_probation;

static uint64_t chunk_count(void) {
    return g_o2n_commit.cap >> g_o2n_commit.shift;
}

static Chunk chunk_no(uint64_t idx) {
    const uint32_t shift = g_o2n_commit.shift;
    return (Chunk){idx, g_o2n_commit.base + (idx << shift), 1ull << shift};
}

static Chunk chunk_of(uint64_t addr) {
    return chunk_no((addr - g_o2n_commit.base) >> g_o2n_commit.shift);
}

/* ---- the record of a chunk ----
   0: the game has it. O2N_ZREC_PROBE: hidden from the game, its memory still
   there. O2N_ZREC_BUSY: whoever wrote that owns the chunk until it writes the
   next record. Any other: where the packed data lies, page of the store + 1. */

static uint32_t rec_now(uint64_t idx) {
    return __atomic_load_n(&g_o2n_commit.zrec[idx], __ATOMIC_ACQUIRE);
}

/* Ends the ownership: who reads rec sees all that was done to the chunk. */
static void rec_set(uint64_t idx, uint32_t rec) {
    __atomic_store_n(&g_o2n_commit.zrec[idx], rec, __ATOMIC_RELEASE);
}

/* Writes `to` if the record is `from`. The record it found: another one than
   `from`, then nothing was written. */
static uint32_t rec_swap(uint64_t idx, uint32_t from, uint32_t to) {
    uint32_t found = from;
    __atomic_compare_exchange_n(&g_o2n_commit.zrec[idx], &found, to, false,
                                __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
    return found;
}

/* Takes a chunk that the game has. Busy is seen by every thread before the
   caller looks at the SVCs in flight: one that names the chunk later than that
   waits in zin. So this one is in the single order of all threads. */
static bool claim_from_game(uint64_t idx) {
    uint32_t from = 0u;
    if (!__atomic_compare_exchange_n(&g_o2n_commit.zrec[idx], &from, O2N_ZREC_BUSY, false,
                                     __ATOMIC_SEQ_CST, __ATOMIC_ACQUIRE))
        return false;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return true;
}

/* Takes a chunk on probation, which ends that. */
static bool claim_from_probation(uint64_t idx) {
    if (rec_swap(idx, O2N_ZREC_PROBE, O2N_ZREC_BUSY) != O2N_ZREC_PROBE)
        return false;
    __atomic_fetch_sub(&g_z.probing, 1u, __ATOMIC_RELAXED);
    return true;
}

/* ---- the last returns ---- */

/* The i-th last one, or NULL if there are not that many among `most`. */
static const Return *return_ago(uint32_t i, uint32_t most) {
    if (i >= most || i >= g_returns.n)
        return NULL;
    return &g_returns.last[(g_returns.n - 1u - i) % RECENT];
}

/* The exception entry notes a fault on a chunk that was there already. Was it
   one of the last returns, then a second thread had touched it meanwhile. */
static void touched_check(void) {
    const uint64_t far = __atomic_load_n(&g_o2n_commit.repeat_far, __ATOMIC_RELAXED);
    if (g_z.seen_far == far)
        return;
    const uint64_t at = chunk_of(far).at;
    const Return *r;
    for (uint32_t i = 0; (r = return_ago(i, 4u)) != NULL; i++) {
        if (r->chunk == at) {
            g_z.touched += 1u;
            break;
        }
    }
    g_z.seen_far = far;
}

/* ---- the store: a record's length in two bytes, then its LZ4 block ---- */

static uint8_t *store_at(uint32_t rec) {
    return (uint8_t *)(uintptr_t)(g_z.store + (uint64_t)(rec - 1u) * PAGE);
}

static uint32_t packed_len(const uint8_t *head) {
    return head[0] + 256u * head[1];
}

/* What a block of len bytes takes in the store. */
static uint32_t packed_pages(uint32_t len) {
    return (2u + len + (PAGE - 1u)) / PAGE;
}

static uint32_t rec_pages(uint32_t rec) {
    return packed_pages(packed_len(store_at(rec)));
}

/* False if the data is not size bytes long, which cannot be right. */
static bool unpack(uint32_t rec, uint8_t *to, uint64_t size) {
    const uint8_t *head = store_at(rec);
    return o2n_lz4_decompress(head + 2, packed_len(head), to, (size_t)size) == (long)size;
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
    uint32_t first = NO_PAGE;
    for (uint32_t p = from; p < end && first == NO_PAGE; p++) {
        row = page_used(p) ? 0u : row + 1u;
        if (row != 0u && row == n)
            first = p + 1u - n;
    }
    if (first != NO_PAGE)
        pages_mark(first, n, true);
    return first;
}

/* Of the store without its reserve: on from the last place, then from the start. */
static uint32_t store_alloc(uint32_t n) {
    const uint32_t top = g_z.npages - ZRAM_RESERVE_PAGES;
    uint32_t p = pages_take(g_z.cursor, top, n);
    if (p == NO_PAGE && g_z.cursor != 0u)
        p = pages_take(0u, top, n);
    if (p != NO_PAGE)
        g_z.cursor = p + n;
    return p;
}

static uint32_t store_map(uint32_t p, uint32_t n) {
    return o2n_commit_svc_map(g_z.store + (uint64_t)p * PAGE, (uint64_t)n * PAGE);
}

static void store_unmap(uint32_t p, uint32_t n) {
    (void)o2n_commit_svc_unmap(g_z.store + (uint64_t)p * PAGE, (uint64_t)n * PAGE);
}

/* n pages with memory, or NO_PAGE; count: note in the log's numbers why not. */
static uint32_t store_room(uint32_t n, bool count) {
    const uint32_t p = store_alloc(n);
    if (p != NO_PAGE && store_map(p, n) == 0u)
        return p;
    if (p != NO_PAGE)
        pages_mark(p, n, false);
    if (count)
        *(p == NO_PAGE ? &g_z.full : &g_z.failed) += 1u;
    return NO_PAGE;
}

static uint32_t reserve_first(void) {
    return g_z.npages - ZRAM_RESERVE_PAGES;
}

/* Writes the block that waits in g_z.out to these pages; its record. */
static uint32_t store_write(uint32_t p, uint32_t pages) {
    const uint32_t rec = p + 1u;
    __atomic_fetch_add(&g_z.store_pages, pages, __ATOMIC_RELAXED);
    memcpy(store_at(rec), g_z.out, 2u + packed_len(g_z.out));
    return rec;
}

/* The reserve keeps its memory. */
static void store_free(uint32_t rec) {
    const uint32_t first = rec - 1u, pages = rec_pages(rec);
    if (first < reserve_first())
        store_unmap(first, pages);
    pages_mark(first, pages, false);
    __atomic_fetch_sub(&g_z.store_pages, pages, __ATOMIC_RELAXED);
}

/* ---- which chunks to leave alone ----
   skip: until the next lap; hot: for some laps, `until` says how many when the
   backoff is on. */

static uint16_t lap_now(void) {
    return (uint16_t)__atomic_load_n(&g_z.laps, __ATOMIC_RELAXED);
}

static void skip_set(uint64_t idx) {
    __atomic_fetch_or(&g_z.skip[idx / 64u], 1ull << (idx % 64u), __ATOMIC_RELAXED);
}

static void hot_set(uint64_t idx) {
    __atomic_fetch_or(&g_z.hot[idx / 64u], 1ull << (idx % 64u), __ATOMIC_RELEASE);
}

/* Not worth another try soon. A wait that is on and ends later stays. */
static void keep_out(uint64_t idx) {
    if (g_z.heat != NULL) {
        const uint16_t now = lap_now(), soonest = (uint16_t)(now + ZRAM_HOT_LAPS);
        uint16_t *until = &g_z.until[idx];
        const uint16_t had = __atomic_load_n(until, __ATOMIC_RELAXED);
        const bool valid = o2n_zheat_out(had, now) &&
                           (uint16_t)(had - now) <= o2n_zheat_laps(O2N_ZHEAT_MAX);
        if (!valid || o2n_zheat_out(soonest, had))
            __atomic_store_n(until, soonest, __ATOMIC_RELAXED);
    }
    hot_set(idx);
    skip_set(idx);
}

/* The same, counted for the log. */
static void refused(uint64_t idx, uint64_t *counter) {
    ++*counter;
    keep_out(idx);
}

/* The game wants the chunk back. True if that is not the first time: then it
   is hot, and with the backoff out for longer than the last time. */
static bool wanted_again(uint64_t idx) {
    const uint64_t bit = 1ull << (idx % 64u);
    uint64_t *was = &g_z.was[idx / 64u];
    if ((*was & bit) == 0u) {
        *was |= bit;
        return false;
    }
    if (g_z.heat != NULL) {
        const uint16_t now = lap_now();
        uint8_t level = __atomic_load_n(&g_z.heat[idx], __ATOMIC_RELAXED);
        uint16_t until = __atomic_load_n(&g_z.until[idx], __ATOMIC_RELAXED);
        o2n_zheat_back(&level, &until, now);
        __atomic_store_n(&g_z.heat[idx], level, __ATOMIC_RELAXED);
        __atomic_store_n(&g_z.until[idx], until, __ATOMIC_RELAXED);
    }
    hot_set(idx);
    return true;
}

/* ---- bringing back ---- */

/* A chunk came back. More than ZRAM_RATE_MAX of them in a second stop the
   compression for a while: twice as long as before if it was still stopped. */
static void rate_note(u64 now) {
    if (armTicksToNs(now - g_z.win_t) >= 1000000000ull) {
        g_z.win_n = 0u;
        g_z.win_t = now;
    }
    g_z.win_n += 1u;
    if (g_z.rate_max < g_z.win_n)
        g_z.rate_max = g_z.win_n;
    if (g_z.win_n != ZRAM_RATE_MAX + 1u)
        return;

    u64 hold = ZRAM_HOLD_MIN_NS;
    if (now < __atomic_load_n(&g_z.hold_until, __ATOMIC_RELAXED))
        hold = 2u * g_z.hold_ns;
    if (hold > ZRAM_HOLD_MAX_NS)
        hold = ZRAM_HOLD_MAX_NS;
    g_z.hold_ns = hold;
    g_z.holds++;
    __atomic_store_n(&g_z.hold_until, now + armNsToTicks(hold), __ATOMIC_RELEASE);
}

/* The chunk (busy) has its data again and the game sees it: gives its store
   pages back, lets it go, and notes how long it took. began: at the fault,
   filling: when its memory was there. */
static void returned(const Chunk *c, uint32_t rec, u64 began, u64 filling) {
    store_free(rec);
    skip_set(c->idx);
    __atomic_fetch_sub(&g_z.now, 1u, __ATOMIC_RELAXED);
    g_z.back++;
    if (wanted_again(c->idx))
        g_z.again++;
    rec_set(c->idx, 0u);

    const u64 done = armGetSystemTick();
    rate_note(done);
    Return *r = &g_returns.last[g_returns.n % RECENT];
    *r = (Return){.chunk = c->at, .t0 = filling, .t1 = done};
    (void)svcGetThreadId(&r->tid, CUR_THREAD_HANDLE);
    g_returns.n++;
    const uint64_t took = armTicksToNs(done - began);
    __atomic_fetch_add(&g_z.back_ns_total, took, __ATOMIC_RELAXED);
    g_z.back_ns_max = took > g_z.back_ns_max ? took : g_z.back_ns_max;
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
static uint32_t stays_packed(const Chunk *c, uint32_t rec, uint64_t *counter, uint32_t rc) {
    rec_set(c->idx, rec);
    ++*counter;
    return rc;
}

/* On probation: its data never left, so it only has to be shown again. */
static uint32_t back_from_probation(const Chunk *c) {
    const uint32_t rc = o2n_heap_reshow(c->at, c->size);
    if (rc != 0u) {
        rec_set(c->idx, O2N_ZREC_PROBE);
        return rc;
    }
    g_z.warm++;
    skip_set(c->idx);
    (void)wanted_again(c->idx);
    __atomic_fetch_sub(&g_z.probing, 1u, __ATOMIC_RELAXED);
    rec_set(c->idx, 0u);
    return 0u;
}

/* Filled at its second address first: the game must not see it half done. */
static uint32_t back_unseen(const Chunk *c, uint32_t rec, u64 began) {
    const uint64_t hidden = o2n_heap_b(c->at);
    uint64_t *counter = &g_z.failed;
    uint32_t rc = map_waiting(hidden, c->size);
    if (rc != 0u)
        return stays_packed(c, rec, counter, rc);

    const u64 filling = armGetSystemTick();
    if (unpack(rec, (uint8_t *)(uintptr_t)hidden, c->size)) {
        rc = o2n_heap_show(c->at, c->size);
    } else {
        counter = &g_z.bad;
        rc = RC_BAD_COPY;
    }
    if (rc != 0u) {
        (void)o2n_commit_svc_unmap(hidden, c->size);
        return stays_packed(c, rec, counter, rc);
    }
    returned(c, rec, began, filling);
    return 0u;
}

/* Without a second address: unpacked beside it, then page by page, each filled
   as soon as it is there. */
static uint32_t back_by_pages(const Chunk *c, uint32_t rec, u64 began) {
    if (!unpack(rec, g_z.ibuf, c->size))
        return stays_packed(c, rec, &g_z.bad, RC_BAD_COPY);
    const u64 filling = armGetSystemTick();
    for (uint64_t off = 0u; off < c->size; off += PAGE) {
        const uint32_t rc = map_waiting(c->at + off, PAGE);
        if (rc != 0u) { /* some pages are there: the record stays busy, and the entry gives up */
            g_z.failed++;
            return rc;
        }
        memcpy((void *)(uintptr_t)(c->at + off), g_z.ibuf + off, PAGE);
    }
    returned(c, rec, began, filling);
    return 0u;
}

/* Before an SVC that names addr: its chunk has its data. A read of it brings
   that back through the exception entry. */
static uint32_t zin(uint64_t addr) {
    const uint64_t idx = chunk_of(addr).idx;
    uint32_t rec = rec_now(idx);
    for (uint32_t tries = 1u; rec != 0u; tries++) {
        if (rec == O2N_ZREC_BUSY)
            svcSleepThread(ZRAM_BUSY_WAIT_NS); /* another thread is at it */
        else
            (void)*(const volatile uint8_t *)(uintptr_t)addr;
        if (tries == 20000u)
            return O2N_COMMIT_RC_LIMIT;
        rec = rec_now(idx);
    }
    return 0u;
}

/* The game gives the chunk up: nothing is left of it here afterwards. */
static void zdrop(uint64_t idx) {
    uint32_t rec;
    while ((rec = rec_now(idx)) != 0u) {
        if (rec == O2N_ZREC_BUSY) {
            svcSleepThread(ZRAM_BUSY_WAIT_NS);
        } else if (rec == O2N_ZREC_PROBE) {
            if (rec_swap(idx, rec, 0u) == rec) {
                __atomic_fetch_sub(&g_z.probing, 1u, __ATOMIC_RELAXED);
                break;
            }
        } else if (rec_swap(idx, rec, O2N_ZREC_BUSY) == rec) {
            store_free(rec);
            __atomic_fetch_sub(&g_z.now, 1u, __ATOMIC_RELAXED);
            rec_set(idx, 0u);
            break;
        }
    }
}

/* ---- packing ---- */

/* Packs the copy in g_z.buf into g_z.out: the pages it needs, or 0 if it does
   not get smaller by a quarter. */
static uint32_t pack_copy(const Chunk *c) {
    const size_t len = o2n_lz4_compress(g_z.buf, (size_t)c->size, g_z.out + 2,
                                        CAP(c->size), g_z.tab);
    if (len == 0u) {
        refused(c->idx, &g_z.small);
        return 0u;
    }
    g_z.out[0] = (uint8_t)len;
    g_z.out[1] = (uint8_t)(len >> 8);
    return packed_pages((uint32_t)len);
}

/* The copy in g_z.buf goes to the store: its record, or 0. */
static uint32_t pack(const Chunk *c) {
    const uint32_t pages = pack_copy(c);
    const uint32_t p = pages != 0u ? store_room(pages, true) : NO_PAGE;
    return p != NO_PAGE ? store_write(p, pages) : 0u;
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

/* Whether an SVC in flight names the chunk, or may do so. */
static bool svc_has(const Chunk *c) {
    Named n = {.lo = c->at, .hi = c->at + c->size, .gate = true};
    if (!o2n_gate_inflight(named_fn, &n)) { /* one could not be read */
        g_z.unread_now++;
        g_z.unread_why |= o2n_gate_inflight_why();
        return true;
    }
    if (!n.hit)
        return false;
    g_z.named_now++;
    if (n.size >= g_z.widest.size)
        g_z.widest = n;
    skip_set(c->idx);
    return true;
}

/* Hides a chunk (busy) from the game: the address where its data can still be
   read, or 0 if it must stay. It must when it has no memory, when an SVC or the
   GPU uses it, and when it is no plain memory. */
static uint64_t hide(const Chunk *c) {
    const uint64_t mapped = __atomic_load_n(&g_o2n_commit.bitmap[c->idx / 64u], __ATOMIC_ACQUIRE);
    if ((mapped & (1ull << (c->idx % 64u))) == 0u)
        return 0u;
    if (svc_has(c)) {
        g_z.named++;
        return 0u;
    }
    bool pool = false;
    uint64_t hidden = 0u;
    if (!o2n_nvn_gpu_held(c->at, c->size, &pool) && o2n_reclaim_ops()->plain(c->at, c->size)) {
        uint32_t rc = 0u;
        g_z.pool_ok += pool ? 1u : 0u;
        hidden = o2n_heap_take(c->at, c->size, &rc);
    }
    if (hidden == 0u)
        refused(c->idx, &g_z.held);
    return hidden;
}

/* The chunk (busy) has left, all but its packed copy: what that saves. */
static uint64_t left(const Chunk *c, uint32_t rec) {
    /* Asked before the record is there: after it the copy may go at any time. */
    const uint64_t saved = c->size - (uint64_t)rec_pages(rec) * PAGE;
    rec_set(c->idx, rec);
    __atomic_fetch_add(&g_z.now, 1u, __ATOMIC_RELAXED);
    g_z.made++;
    g_z.saved += saved;
    return saved;
}

/* It does not leave: the game sees it again and has it. */
static uint64_t stays(const Chunk *c) {
    (void)o2n_heap_reshow(c->at, c->size);
    rec_set(c->idx, 0u);
    return 0u;
}

/* Whether the packed copy is what stands at `data` now. */
static bool same_data(const Chunk *c, uint32_t rec, uint64_t data) {
    return unpack(rec, g_z.buf, c->size) &&
           memcmp(g_z.buf, (const void *)(uintptr_t)data, (size_t)c->size) == 0;
}

/* Returns the memory of a hidden chunk, and finds the pages its packed copy goes
   to, or NO_PAGE (then the memory stays). First of the reserve, which always has
   memory, as there may be none just now; else of the store. */
static uint32_t trade(const Chunk *c, uint64_t hidden, uint32_t pages) {
    const uint32_t spare = pages_take(reserve_first(), g_z.npages, pages);
    const uint32_t p = spare != NO_PAGE ? spare : store_room(pages, true);
    if (p == NO_PAGE)
        return NO_PAGE;
    if (o2n_commit_svc_unmap(hidden, c->size) != 0u) {
        if (p != spare)
            store_unmap(p, pages);
        pages_mark(p, pages, false);
        g_z.failed++;
        return NO_PAGE;
    }
    if (p != spare)
        return p;

    /* What the chunk had is free now: enough to leave the reserve at once. If
       not, o2n_zram_reserve_tidy does it later. */
    const uint32_t outside = store_room(pages, false);
    if (outside == NO_PAGE) {
        g_z.reserved++;
        g_res[spare - reserve_first()] = c->idx + 1u;
        return spare;
    }
    pages_mark(spare, pages, false);
    return outside;
}

static uint64_t pattern(uint64_t i) {
    return (i % 61u) * 0x0101010101010101ull;
}

bool o2n_zram_may_give(bool urgent) {
    return urgent || armGetSystemTick() >= __atomic_load_n(&g_z.hold_until, __ATOMIC_ACQUIRE);
}

uint32_t o2n_zram_fault(uint64_t idx) {
    touched_check();
    const uint32_t rec = rec_now(idx);
    if (rec == O2N_ZREC_BUSY)
        return 1u;
    /* None, or another thread was faster: the access is tried again. */
    if (rec == 0u || rec_swap(idx, rec, O2N_ZREC_BUSY) != rec)
        return 0u;

    const u64 began = armGetSystemTick();
    const Chunk c = chunk_no(idx);
    if (rec == O2N_ZREC_PROBE)
        return back_from_probation(&c);
    return o2n_heap_inside(c.at, c.size) ? back_unseen(&c, rec, began)
                                         : back_by_pages(&c, rec, began);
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
    const Chunk c = chunk_of(addr);
    const void *data = (const void *)(uintptr_t)c.at;
    if (o2n_reclaim_ops()->plain(c.at, c.size) &&
        o2n_safe_copy(g_z.buf, data, (size_t)c.size) == 0)
        return pack(&c);
    refused(c.idx, &g_z.unread);
    return 0u;
}

/* While the game runs. What was written since prepare is found, as nothing can
   write once the chunk is hidden. */
uint64_t o2n_zram_commit_live(uint64_t addr, uint32_t rec) {
    if (rec == 0u)
        return 0u;
    const Chunk c = chunk_of(addr);
    if (!o2n_commit_has_holes(&g_o2n_commit, c.at) && claim_from_game(c.idx)) {
        const uint64_t hidden = hide(&c);
        if (hidden == 0u) {
            rec_set(c.idx, 0u);
        } else if (!same_data(&c, rec, hidden)) {
            g_z.changed++;
            skip_set(c.idx);
            (void)stays(&c);
        } else if (o2n_commit_svc_unmap(hidden, c.size) != 0u) {
            g_z.failed++;
            (void)stays(&c);
        } else {
            g_z.live++;
            return left(&c, rec);
        }
    }
    store_free(rec);
    return 0u;
}

bool o2n_zram_in_store(uint64_t addr, uint64_t size) {
    return g_z.store != 0u && addr < g_z.store + O2N_ZRAM_STORE_SIZE &&
           addr + size > g_z.store;
}

/* Packs a chunk and returns its memory in one go, for a thread that waits for
   memory: one the game has (fresh), or else one on probation. */
uint64_t o2n_zram_squeeze(uint64_t addr, bool fresh) {
    const Chunk c = chunk_of(addr);
    if (o2n_commit_has_holes(&g_o2n_commit, c.at))
        return 0u;
    const bool had = fresh && claim_from_game(c.idx);
    if (!had && !claim_from_probation(c.idx))
        return 0u;
    const uint64_t hidden = had ? hide(&c) : o2n_heap_b(c.at);
    if (hidden == 0u) {
        rec_set(c.idx, 0u);
        return 0u;
    }

    memcpy(g_z.buf, (const void *)(uintptr_t)hidden, (size_t)c.size);
    const uint32_t pages = pack_copy(&c);
    const uint32_t p = pages != 0u ? trade(&c, hidden, pages) : NO_PAGE;
    if (p == NO_PAGE)
        return stays(&c);
    const uint64_t saved = left(&c, store_write(p, pages));
    o2n_commit_oom_freed(&g_o2n_commit);
    g_z.squeezed++;
    if (!had)
        g_z.cold++;
    return saved;
}

/* Moves the records in the reserve out of it, as far as there is memory. */
void o2n_zram_reserve_tidy(void) {
    if (!g_z.on)
        return;
    for (uint32_t slot = 0; slot < ZRAM_RESERVE_PAGES; slot++) {
        if (g_res[slot] == 0u)
            continue;
        const uint64_t idx = g_res[slot] - 1u;
        const uint32_t from = reserve_first() + slot, rec = from + 1u;
        const uint32_t found = rec_swap(idx, rec, O2N_ZREC_BUSY);
        if (found == O2N_ZREC_BUSY)
            continue; /* the next call sees what became of it */
        if (found == rec) {
            const uint32_t pages = rec_pages(rec), to = store_room(pages, false);
            if (to == NO_PAGE) {
                rec_set(idx, rec);
                break;
            }
            memcpy(store_at(to + 1u), store_at(rec), (size_t)pages * PAGE);
            rec_set(idx, to + 1u);
            pages_mark(from, pages, false);
            g_z.tidied++;
        }
        g_res[slot] = 0u;
    }
}

bool o2n_zram_probe(uint64_t addr) {
    const Chunk c = chunk_of(addr);
    if (g_probation.n >= PROBE_MAX || o2n_commit_has_holes(&g_o2n_commit, c.at) ||
        !claim_from_game(c.idx))
        return false;
    const bool hidden = hide(&c) != 0u;
    if (hidden) {
        const uint32_t end = (g_probation.head + g_probation.n++) % PROBE_MAX;
        g_probation.at[end].t = armGetSystemTick();
        g_probation.at[end].addr = c.at;
        __atomic_fetch_add(&g_z.probing, 1u, __ATOMIC_RELAXED);
        g_z.probed++;
    }
    rec_set(c.idx, hidden ? O2N_ZREC_PROBE : 0u);
    return hidden;
}

/* The oldest first; one that came back since is dropped from the list here. */
uint32_t o2n_zram_cold(uint64_t *addrs, uint32_t max, uint64_t min_age_ns) {
    const u64 t = armGetSystemTick();
    uint32_t found = 0u;
    for (; found < max && g_probation.n != 0u; g_probation.n--) {
        const uint64_t at = g_probation.at[g_probation.head].addr;
        if (armTicksToNs(t - g_probation.at[g_probation.head].t) < min_age_ns)
            break;
        g_probation.head = (g_probation.head + 1u) % PROBE_MAX;
        if (rec_now(chunk_of(at).idx) == O2N_ZREC_PROBE)
            addrs[found++] = at;
    }
    return found;
}

bool o2n_zram_copy_cold(uint64_t addr) {
    const Chunk c = chunk_of(addr);
    if (rec_swap(c.idx, O2N_ZREC_PROBE, O2N_ZREC_BUSY) != O2N_ZREC_PROBE)
        return false;
    memcpy(g_z.buf, (const void *)(uintptr_t)o2n_heap_b(c.at), (size_t)c.size);
    rec_set(c.idx, O2N_ZREC_PROBE); /* still on it, as nobody saw the copying */
    return true;
}

uint32_t o2n_zram_pack_copied(uint64_t addr) {
    const Chunk c = chunk_of(addr);
    return pack(&c);
}

/* The end of a probation: rec holds what copy_cold read, and nobody could write
   since. With rec 0 the game gets the chunk back. */
uint64_t o2n_zram_evict(uint64_t addr, uint32_t rec) {
    const Chunk c = chunk_of(addr);
    const bool mine = claim_from_probation(c.idx);
    if (mine && rec != 0u) {
        if (o2n_commit_svc_unmap(o2n_heap_b(c.at), c.size) == 0u) {
            g_z.cold++;
            return left(&c, rec);
        }
        g_z.failed++;
    }
    o2n_zram_forget(rec);
    return mine ? stays(&c) : 0u;
}

uint32_t o2n_zram_probing(void) {
    return __atomic_load_n(&g_z.probing, __ATOMIC_RELAXED);
}

void o2n_zram_forget(uint32_t rec) {
    if (rec != 0u)
        store_free(rec);
}

/* With the game paused: write protected, compared, unmapped. */
uint64_t o2n_zram_commit(uint64_t addr, uint32_t rec, const O2nReclaimOps *ops) {
    if (rec == 0u)
        return 0u;
    const Chunk c = chunk_of(addr);
    if (rec_now(c.idx) == 0u && !o2n_commit_has_holes(&g_o2n_commit, c.at) &&
        ops->plain(c.at, c.size) && ops->protect(c.at, c.size, false) == 0u) {
        if (same_data(&c, rec, c.at)) {
            rec_set(c.idx, O2N_ZREC_BUSY); /* no thread of the game runs */
            if (ops->unmap(c.at, c.size) == 0u)
                return left(&c, rec);
            rec_set(c.idx, 0u);
            g_z.failed++;
        } else {
            skip_set(c.idx);
            g_z.changed++;
        }
        (void)ops->protect(c.at, c.size, true);
    }
    store_free(rec);
    return 0u;
}

void o2n_zram_log_recent(uint64_t now) {
    if (g_z.on)
        touched_check();
    const Return *r;
    for (uint32_t i = 0; (r = return_ago(i, 8u)) != NULL; i++) {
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

/* Which of these hot chunks (bits of word k) are out no more. */
static uint64_t waits_over(uint64_t bits, uint64_t k, uint16_t now, bool waiting) {
    uint64_t over = 0u;
    for (; bits != 0u; bits &= bits - 1u) {
        const uint64_t idx = 64u * k + (uint64_t)__builtin_ctzll(bits);
        if (idx >= chunk_count())
            break;
        if (out_no_more(__atomic_load_n(&g_z.until[idx], __ATOMIC_RELAXED), now, waiting))
            over |= bits & -bits;
    }
    return over;
}

/* A new lap: what was skipped may be tried again, but for the hot ones. Those
   are let go when their own wait is over, without the backoff all together. */
void o2n_zram_lap(bool waiting) {
    const uint64_t words = (chunk_count() + 63u) / 64u;
    const uint64_t lap = __atomic_add_fetch(&g_z.laps, 1u, __ATOMIC_RELAXED);
    if (g_z.heat == NULL && lap % ZRAM_HOT_LAPS == 0u) {
        for (uint64_t k = 0; k < words; k++)
            __atomic_store_n(&g_z.hot[k], 0u, __ATOMIC_RELEASE);
    }
    for (uint64_t k = 0; k < words; k++) {
        uint64_t *hot = &g_z.hot[k];
        if (g_z.heat != NULL) {
            const uint16_t now = (uint16_t)lap;
            const uint64_t go = waits_over(__atomic_load_n(hot, __ATOMIC_ACQUIRE), k, now, waiting);
            if (go != 0u) {
                __atomic_fetch_and(hot, ~go, __ATOMIC_ACQ_REL);
                /* One that came back meanwhile stays hot. */
                const uint64_t stay = go & ~waits_over(go, k, now, waiting);
                if (stay != 0u)
                    __atomic_fetch_or(hot, stay, __ATOMIC_RELEASE);
            }
        }
        __atomic_store_n(&g_z.skip[k], __atomic_load_n(hot, __ATOMIC_ACQUIRE), __ATOMIC_RELAXED);
    }
}

/* Whether the store fits below the side range, free and above the heap's second
   view. */
static bool store_fits(uint64_t base) {
    MemoryInfo there = {0};
    u32 page = 0;
    return base > g_o2n_gate.lazy_alias && !R_FAILED(svcQueryMemory(&there, &page, base)) &&
           there.type == MemType_Unmapped &&
           there.addr + there.size >= base + O2N_ZRAM_STORE_SIZE;
}

/* The tables of the backoff; without memory for them it stays off. */
static void backoff_start(uint64_t chunks) {
    uint8_t *heat = calloc((size_t)chunks, sizeof(*heat));
    uint16_t *until = calloc((size_t)chunks, sizeof(*until));
    if (heat != NULL && until != NULL) {
        g_z.until = until;
        g_z.heat = heat; /* this one says whether the backoff is on */
        return;
    }
    free(until);
    free(heat);
    O2N_ERR("RAM compression: no memory for the backoff's %lu KiB; zram_hot_backoff off",
            (unsigned long)(chunks * (sizeof(*heat) + sizeof(*until)) >> 10));
}

bool o2n_zram_start(void) {
    O2nCommit *c = &g_o2n_commit;
    if (!c->enabled || !g_o2n_gate.lazy_side || c->shift > 16u || !o2n_commit_safe_reads()) {
        O2N_ERR("RAM compression: off (needs lazy memory with its side range, chunks of at most 64 KiB and the safe copy)");
        return false;
    }
    const uint64_t base = g_o2n_gate.lazy_side - O2N_ZRAM_STORE_SIZE;
    if (!store_fits(base)) {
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
    if (g_z.backoff)
        backoff_start(chunks);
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
    const uint32_t rrc = store_map(reserve_first(), ZRAM_RESERVE_PAGES);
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
    g_returns.n = 0u;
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

    if (g_z.heat != NULL) {
        uint32_t by[O2N_ZHEAT_MAX + 1u] = {0};
        const uint16_t now = lap_now();
        for (uint64_t idx = 0, hot = 0; idx < chunk_count(); idx++, hot >>= 1) {
            if (idx % 64u == 0u)
                hot = __atomic_load_n(&g_z.hot[idx / 64u], __ATOMIC_ACQUIRE);
            if ((hot & 1u) != 0u &&
                o2n_zheat_out(__atomic_load_n(&g_z.until[idx], __ATOMIC_RELAXED), now)) {
                const uint8_t level = __atomic_load_n(&g_z.heat[idx], __ATOMIC_RELAXED);
                by[level < O2N_ZHEAT_MAX ? level : O2N_ZHEAT_MAX]++;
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
        const O2nGateNamer *who = &g_z.widest.who;
        uint32_t ki = who->kind < 5u ? who->kind : 1u;
        O2N_INFO_LONG("RAM compression: since the last line %lu chunks were not taken because an SVC in flight names them "
                      "(the widest: svc 0x%x of the thread with TLS 0x%lx, %s, [0x%lx, +0x%lx)) and %lu because the SVCs in flight could not be listed "
                      "(why 0x%x); in-flight slots taken %u of %u, %u threads without one",
                      (unsigned long)g_z.named_now,
                      who->svc,
                      (unsigned long)who->owner,
                      k_kinds[ki],
                      (unsigned long)g_z.widest.at,
                      (unsigned long)g_z.widest.size,
                      (unsigned long)g_z.unread_now,
                      g_z.unread_why,
                      taken, O2N_GATE_MAX_THREADS, without);
        g_z.named_now = 0u;
        g_z.unread_now = 0u;
        g_z.widest.at = 0u;
        g_z.widest.size = 0u;
        g_z.unread_why = 0u;
    }
}
