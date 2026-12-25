/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <malloc.h>
#include <string.h>
#include <switch.h>

#include "commit_priv.h"
#include "o2n/boot.h"
#include "o2n/codec.h"
#include "o2n/commit_boot.h"
#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/heapalias.h"
#include "o2n/log.h"
#include "o2n/reclaim.h"
#include "o2n/util.h"
#include "o2n/zram.h"

#define NO_PAGE UINT32_MAX
#define RC_BAD_COPY 0xdeadu /* for the entry: no kernel result */
#define CAP(chunk) ((chunk) / 4u * 3u - 2u)
#define ZRAM_RESERVE_PAGES 64u
#define ZRAM_HOT_LAPS 8u
#define ZRAM_RATE_MAX 100u
#define WAIT_LEVELS 5u /* the highest */
#define STORE_SIZE (1024ull << 20)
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

/* A range that a call in flight names, and how. */
typedef struct {
    uint64_t at, size;
    O2nGateNamer who;
} Named;

uint64_t g_o2n_zstack_top;

static bool g_on;

/* The store and its page map: a bit per page, 1: taken. */
#define STORE_PAGES ((uint32_t)(STORE_SIZE / O2N_COMMIT_PAGE))
static struct {
    uint64_t at;
    uint64_t *taken;
    uint32_t cursor; /* where the next search starts */
} g_store;

/* Where a chunk is worked on, one at a time. */
static struct {
    uint8_t *copy;     /* what it had, or what its packed copy has */
    uint8_t *unpacked; /* by the exception entry; only without a second address */
    uint8_t *packed;
    uint16_t *places; /* the packer's table */
} g_work;

/* Which chunks a lap leaves alone, a bit each, how often the chunks were gone
   through, and since when this time. With the backoff each has a level too, and the
   lap it is out until. */
static struct {
    uint64_t n;
    u64 began;
    uint64_t *skip, *was, *hot;
    bool backoff;
    uint8_t *level;
    uint16_t *until;
} g_laps;

/* How many came back in this second, and the stop that too many bring. */
static struct {
    u64 since;
    uint32_t n, most;
    u64 hold_until, hold_ns;
    uint32_t holds;
} g_rate;

/* For the log. now and store_pages are also changed by the exception entry. */
static struct {
    uint64_t now, store_pages, made, saved;
    uint64_t back, again, touched;
    uint64_t back_ns_max, back_ns_total;
    /* why a chunk stayed */
    uint64_t small, unread, changed, full, failed, bad, named, held;
    /* ways to go */
    uint64_t probed, warm, cold, squeezed;
    uint64_t pool_ok; /* in a pool, but in no block that the GPU reads */
    uint64_t reserved, tidied;
} g_n;

/* What calls in flight kept here since the last status line. */
static struct {
    uint64_t named, unlisted;
    uint32_t why; /* they could not be listed */
    Named widest;
} g_calls;

/* The last returns, for a crash report; n counts all of them. */
static struct {
    Return last[RECENT];
    uint32_t n;
    uint64_t far; /* the repeated fault that was looked at last */
} g_returns;

/* Whose record starts at each page of the reserve: the chunk's index + 1. */
static uint32_t g_res[ZRAM_RESERVE_PAGES];

/* The chunks put on probation, the oldest at head. */
static struct {
    struct {
        uint64_t addr;
        u64 t; /* since when */
    } at[PROBE_MAX];
    uint32_t head;
    uint32_t n;
    uint32_t hidden; /* those that are still on it; the exception entry takes some off */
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
    __atomic_fetch_sub(&g_probation.hidden, 1u, __ATOMIC_RELAXED);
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
    if (g_returns.far == far)
        return;
    const uint64_t at = chunk_of(far).at;
    const Return *r;
    for (uint32_t i = 0; (r = return_ago(i, 4u)) != NULL; i++) {
        if (r->chunk == at) {
            g_n.touched += 1u;
            break;
        }
    }
    g_returns.far = far;
}

/* ---- the store: a record's length in two bytes, then its LZ4 block ---- */

static uint64_t page_addr(uint32_t p) {
    return g_store.at + (uint64_t)O2N_COMMIT_PAGE * p;
}

static uint8_t *store_at(uint32_t rec) {
    return (uint8_t *)(uintptr_t)page_addr(rec - 1u);
}

static uint32_t packed_len(const uint8_t *head) {
    return head[0] + 256u * head[1];
}

/* What a block of len bytes takes in the store. */
static uint32_t packed_pages(uint32_t len) {
    return (2u + len + (O2N_COMMIT_PAGE - 1u)) / O2N_COMMIT_PAGE;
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
    uint64_t w = __atomic_load_n(&g_store.taken[p / 64u], __ATOMIC_ACQUIRE);
    return (w & (1ull << (p % 64u))) != 0u;
}

/* Sets or clears the bits of pages p to p + n, a word of the map at a time. */
static void pages_mark(uint32_t p, uint32_t n, bool used) {
    while (n != 0u) {
        const uint32_t bit = p % 64u;
        const uint32_t here = n < 64u - bit ? n : 64u - bit;
        const uint64_t mask = (~0ull >> (64u - here)) << bit;
        uint64_t *word = &g_store.taken[p / 64u];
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

/* The last pages of the store are the reserve. */
static uint32_t reserve_first(void) {
    return STORE_PAGES - ZRAM_RESERVE_PAGES;
}

/* Of the store without its reserve: on from the last place, then from the start. */
static uint32_t store_alloc(uint32_t n) {
    uint32_t p = pages_take(g_store.cursor, reserve_first(), n);
    if (p == NO_PAGE && g_store.cursor != 0u)
        p = pages_take(0u, reserve_first(), n);
    if (p != NO_PAGE)
        g_store.cursor = p + n;
    return p;
}

static uint32_t store_map(uint32_t p, uint32_t n) {
    return o2n_commit_svc_map(page_addr(p), (uint64_t)O2N_COMMIT_PAGE * n);
}

static void store_unmap(uint32_t p, uint32_t n) {
    (void)o2n_commit_svc_unmap(page_addr(p), (uint64_t)O2N_COMMIT_PAGE * n);
}

/* n pages with memory, or NO_PAGE; count: note in the log's numbers why not. */
static uint32_t store_room(uint32_t n, bool count) {
    const uint32_t p = store_alloc(n);
    if (p != NO_PAGE && store_map(p, n) == 0u)
        return p;
    if (p != NO_PAGE)
        pages_mark(p, n, false);
    if (count)
        *(p == NO_PAGE ? &g_n.full : &g_n.failed) += 1u;
    return NO_PAGE;
}

/* Writes the block that waits in g_work.packed to these pages; its record. */
static uint32_t store_write(uint32_t p, uint32_t pages) {
    const uint32_t rec = p + 1u;
    __atomic_fetch_add(&g_n.store_pages, pages, __ATOMIC_RELAXED);
    memcpy(store_at(rec), g_work.packed, 2u + packed_len(g_work.packed));
    return rec;
}

/* The reserve keeps its memory. */
static void store_free(uint32_t rec) {
    const uint32_t first = rec - 1u, pages = rec_pages(rec);
    if (first < reserve_first())
        store_unmap(first, pages);
    pages_mark(first, pages, false);
    __atomic_fetch_sub(&g_n.store_pages, pages, __ATOMIC_RELAXED);
}

/* ---- which chunks to leave alone ----
   skip: until the next lap; hot: for some laps, `until` says how many when the
   backoff is on. */

/* How long a chunk stays out with the backoff: twice as long at each level. Lap
   numbers wrap, so only their distance counts. */
typedef struct {
    uint8_t level;
    uint16_t until;
} Wait;

static uint32_t wait_laps(uint8_t level) {
    return 2u << level;
}

static bool waits(uint16_t until, uint16_t now) {
    return (int16_t)(uint16_t)(until - now) > 0;
}

/* Wanted back at lap `now`: out for longer than the last time, or shorter if it
   was not missed for as long as it was out. */
static Wait next_wait(Wait w, uint16_t now) {
    const int32_t unmissed = (int16_t)(uint16_t)(now - w.until);
    if (w.level == 0u || unmissed < (int32_t)wait_laps(w.level))
        w.level += w.level < WAIT_LEVELS ? 1u : 0u;
    else if (w.level > 1u)
        w.level--;
    w.until = (uint16_t)(now + wait_laps(w.level));
    return w;
}

static uint16_t lap_now(void) {
    return (uint16_t)__atomic_load_n(&g_laps.n, __ATOMIC_RELAXED);
}

static void skip_set(uint64_t idx) {
    __atomic_fetch_or(&g_laps.skip[idx / 64u], 1ull << (idx % 64u), __ATOMIC_RELAXED);
}

static void hot_set(uint64_t idx) {
    __atomic_fetch_or(&g_laps.hot[idx / 64u], 1ull << (idx % 64u), __ATOMIC_RELEASE);
}

/* Not worth another try soon. A wait that is on and ends later stays. */
static void keep_out(uint64_t idx) {
    if (g_laps.backoff) {
        const uint16_t now = lap_now(), soonest = (uint16_t)(now + ZRAM_HOT_LAPS);
        uint16_t *until = &g_laps.until[idx];
        const uint16_t had = __atomic_load_n(until, __ATOMIC_RELAXED);
        const bool valid = waits(had, now) && (uint16_t)(had - now) <= wait_laps(WAIT_LEVELS);
        if (!valid || waits(soonest, had))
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
    uint64_t *was = &g_laps.was[idx / 64u];
    if ((*was & bit) == 0u) {
        *was |= bit;
        return false;
    }
    if (g_laps.backoff) {
        const uint16_t now = lap_now();
        const Wait had = {__atomic_load_n(&g_laps.level[idx], __ATOMIC_RELAXED),
                          __atomic_load_n(&g_laps.until[idx], __ATOMIC_RELAXED)};
        const Wait next = next_wait(had, now);
        __atomic_store_n(&g_laps.level[idx], next.level, __ATOMIC_RELAXED);
        __atomic_store_n(&g_laps.until[idx], next.until, __ATOMIC_RELAXED);
    }
    hot_set(idx);
    return true;
}

/* ---- bringing back ---- */

/* A chunk came back. More than ZRAM_RATE_MAX of them in a second stop the
   compression for a while: twice as long as before if it was still stopped. */
static void rate_note(u64 now) {
    if (armTicksToNs(now - g_rate.since) >= 1000000000ull) {
        g_rate.n = 0u;
        g_rate.since = now;
    }
    g_rate.n += 1u;
    if (g_rate.most < g_rate.n)
        g_rate.most = g_rate.n;
    if (g_rate.n != ZRAM_RATE_MAX + 1u)
        return;

    u64 hold = ZRAM_HOLD_MIN_NS;
    if (now < __atomic_load_n(&g_rate.hold_until, __ATOMIC_RELAXED))
        hold = 2u * g_rate.hold_ns;
    if (hold > ZRAM_HOLD_MAX_NS)
        hold = ZRAM_HOLD_MAX_NS;
    g_rate.hold_ns = hold;
    g_rate.holds++;
    __atomic_store_n(&g_rate.hold_until, now + armNsToTicks(hold), __ATOMIC_RELEASE);
}

/* The chunk (busy) has its data again and the game sees it: gives its store
   pages back, lets it go, and notes how long it took. began: at the fault,
   filling: when its memory was there. */
static void returned(const Chunk *c, uint32_t rec, u64 began, u64 filling) {
    store_free(rec);
    skip_set(c->idx);
    __atomic_fetch_sub(&g_n.now, 1u, __ATOMIC_RELAXED);
    g_n.back++;
    if (wanted_again(c->idx))
        g_n.again++;
    rec_set(c->idx, 0u);

    const u64 done = armGetSystemTick();
    rate_note(done);
    Return *r = &g_returns.last[g_returns.n % RECENT];
    *r = (Return){.chunk = c->at, .t0 = filling, .t1 = done};
    (void)svcGetThreadId(&r->tid, CUR_THREAD_HANDLE);
    g_returns.n++;
    const uint64_t took = armTicksToNs(done - began);
    __atomic_fetch_add(&g_n.back_ns_total, took, __ATOMIC_RELAXED);
    g_n.back_ns_max = took > g_n.back_ns_max ? took : g_n.back_ns_max;
}

/* Maps memory at `at`; when there is none, waits for reclaim passes. */
static uint32_t map_waiting(uint64_t at, uint64_t size) {
    O2nOomPatience patience = {0};
    uint32_t rc = o2n_commit_svc_map(at, size);
    while (o2n_commit_rc_waits(rc) && o2n_commit_oom_again(&patience))
        rc = o2n_commit_svc_map(at, size);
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
    g_n.warm++;
    skip_set(c->idx);
    (void)wanted_again(c->idx);
    __atomic_fetch_sub(&g_probation.hidden, 1u, __ATOMIC_RELAXED);
    rec_set(c->idx, 0u);
    return 0u;
}

/* Filled at its second address first: the game must not see it half done. */
static uint32_t back_unseen(const Chunk *c, uint32_t rec, u64 began) {
    const uint64_t hidden = o2n_heap_b(c->at);
    uint64_t *counter = &g_n.failed;
    uint32_t rc = map_waiting(hidden, c->size);
    if (rc != 0u)
        return stays_packed(c, rec, counter, rc);

    const u64 filling = armGetSystemTick();
    if (unpack(rec, (uint8_t *)(uintptr_t)hidden, c->size)) {
        rc = o2n_heap_show(c->at, c->size);
    } else {
        counter = &g_n.bad;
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
    if (!unpack(rec, g_work.unpacked, c->size))
        return stays_packed(c, rec, &g_n.bad, RC_BAD_COPY);
    const u64 filling = armGetSystemTick();
    for (uint64_t off = 0u; off < c->size; off += O2N_COMMIT_PAGE) {
        const uint32_t rc = map_waiting(c->at + off, O2N_COMMIT_PAGE);
        if (rc != 0u) { /* some pages are there: the record stays busy, and the entry gives up */
            g_n.failed++;
            return rc;
        }
        memcpy((void *)(uintptr_t)(c->at + off), g_work.unpacked + off, O2N_COMMIT_PAGE);
    }
    returned(c, rec, began, filling);
    return 0u;
}

/* Before an SVC that names addr: its chunk has its data. A read of it brings
   that back through the exception entry. After 2 s it gives up, as if there
   were no memory. */
static uint32_t zin(uint64_t addr) {
    const uint64_t idx = chunk_of(addr).idx;
    uint32_t rec = rec_now(idx);
    for (uint32_t tries = 1u; rec != 0u; tries++) {
        if (rec == O2N_ZREC_BUSY)
            svcSleepThread(ZRAM_BUSY_WAIT_NS); /* another thread is at it */
        else
            (void)*(const volatile uint8_t *)(uintptr_t)addr;
        if (tries == 20000u) {
            O2N_ERR("RAM compression: a system call waited 2 s for chunk 0x%lx (record 0x%x) and goes on without it",
                    LU(addr), rec);
            return O2N_COMMIT_RC_LIMIT;
        }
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
                __atomic_fetch_sub(&g_probation.hidden, 1u, __ATOMIC_RELAXED);
                break;
            }
        } else if (rec_swap(idx, rec, O2N_ZREC_BUSY) == rec) {
            store_free(rec);
            __atomic_fetch_sub(&g_n.now, 1u, __ATOMIC_RELAXED);
            rec_set(idx, 0u);
            break;
        }
    }
}

/* ---- packing ---- */

/* Packs the copy in g_work.copy into g_work.packed: the pages it needs, or 0 if it does
   not get smaller by a quarter. */
static uint32_t pack_copy(const Chunk *c) {
    const size_t len = o2n_lz4_compress(g_work.copy, (size_t)c->size, g_work.packed + 2,
                                        CAP(c->size), g_work.places);
    if (len == 0u) {
        refused(c->idx, &g_n.small);
        return 0u;
    }
    g_work.packed[0] = (uint8_t)len;
    g_work.packed[1] = (uint8_t)(len >> 8);
    return packed_pages((uint32_t)len);
}

/* The copy in g_work.copy goes to the store: its record, or 0. */
static uint32_t pack(const Chunk *c) {
    const uint32_t pages = pack_copy(c);
    const uint32_t p = pages != 0u ? store_room(pages, true) : NO_PAGE;
    return p != NO_PAGE ? store_write(p, pages) : 0u;
}

/* The search for a range that meets a chunk. */
typedef struct {
    const Chunk *chunk;
    bool found;
    Named widest; /* of those that do */
} Search;

static void search_range(void *ctx, const O2nGateNamer *who, uint64_t addr, uint64_t size) {
    Search *s = (Search *)ctx;
    const Chunk *c = s->chunk;
    if (size == 0u || addr >= c->at + c->size || addr + size <= c->at)
        return;
    s->found = true;
    if (size >= s->widest.size) {
        s->widest.at = addr;
        s->widest.size = size;
        s->widest.who = *who;
    }
}

/* Whether an SVC in flight names the chunk, or may do so. */
static bool svc_has(const Chunk *c) {
    Search s = {.chunk = c};
    if (!o2n_gate_inflight(search_range, &s)) { /* one could not be read */
        g_calls.unlisted++;
        g_calls.why |= o2n_gate_inflight_why();
        return true;
    }
    if (s.found) {
        g_calls.named++;
        if (s.widest.size >= g_calls.widest.size)
            g_calls.widest = s.widest;
        skip_set(c->idx);
    }
    return s.found;
}

/* Hides a chunk (busy) from the game: the address where its data can still be
   read, or 0 if it must stay. It must when it has no memory, when an SVC or the
   GPU uses it, and when it is no plain memory. */
static uint64_t hide(const Chunk *c) {
    const uint64_t mapped = __atomic_load_n(&g_o2n_commit.bitmap[c->idx / 64u], __ATOMIC_ACQUIRE);
    if ((mapped & (1ull << (c->idx % 64u))) == 0u)
        return 0u;
    if (svc_has(c)) {
        g_n.named++;
        return 0u;
    }
    uint64_t hidden = 0u;
    const O2nGpuHold hold = o2n_nvn_gpu_hold(c->at, c->size);
    if (hold != O2N_GPU_HOLDS && g_o2n_reclaim_ops.plain(c->at, c->size)) {
        g_n.pool_ok += hold == O2N_GPU_POOL_FREE ? 1u : 0u;
        hidden = o2n_heap_take(c->at, c->size).at;
    }
    if (hidden == 0u)
        refused(c->idx, &g_n.held);
    return hidden;
}

/* The chunk (busy) has left, all but its packed copy: what that saves. */
static uint64_t left(const Chunk *c, uint32_t rec) {
    /* Asked before the record is there: after it the copy may go at any time. */
    const uint64_t saved = c->size - (uint64_t)rec_pages(rec) * O2N_COMMIT_PAGE;
    rec_set(c->idx, rec);
    __atomic_fetch_add(&g_n.now, 1u, __ATOMIC_RELAXED);
    g_n.made++;
    g_n.saved += saved;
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
    return unpack(rec, g_work.copy, c->size) &&
           memcmp(g_work.copy, (const void *)(uintptr_t)data, (size_t)c->size) == 0;
}

/* Returns the memory of a hidden chunk, and finds the pages its packed copy goes
   to, or NO_PAGE (then the memory stays). First of the reserve, which always has
   memory, as there may be none just now; else of the store. */
static uint32_t trade(const Chunk *c, uint64_t hidden, uint32_t pages) {
    const uint32_t spare = pages_take(reserve_first(), STORE_PAGES, pages);
    const uint32_t p = spare != NO_PAGE ? spare : store_room(pages, true);
    if (p == NO_PAGE)
        return NO_PAGE;
    if (o2n_commit_svc_unmap(hidden, c->size) != 0u) {
        if (p != spare)
            store_unmap(p, pages);
        pages_mark(p, pages, false);
        g_n.failed++;
        return NO_PAGE;
    }
    if (p != spare)
        return p;

    /* What the chunk had is free now: enough to leave the reserve at once. If
       not, o2n_zram_reserve_tidy does it later. */
    const uint32_t outside = store_room(pages, false);
    if (outside == NO_PAGE) {
        g_n.reserved++;
        g_res[spare - reserve_first()] = c->idx + 1u;
        return spare;
    }
    pages_mark(spare, pages, false);
    return outside;
}

static uint64_t pattern(uint64_t i) {
    return (i % 61u) * 0x0101010101010101ull;
}

bool o2n_zram_on_hold(void) {
    return armGetSystemTick() < __atomic_load_n(&g_rate.hold_until, __ATOMIC_ACQUIRE);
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
    *n = __atomic_load_n(&g_n.back, __ATOMIC_RELAXED);
    *ns = __atomic_load_n(&g_n.back_ns_total, __ATOMIC_RELAXED);
}

O2nZramMode o2n_zram_mode(void) {
    if (!g_on)
        return O2N_ZRAM_OFF;
    return g_laps.backoff ? O2N_ZRAM_BACKOFF : O2N_ZRAM_ON;
}

bool o2n_zram_may_pick(uint64_t addr) {
    if (!o2n_commit_whole(&g_o2n_commit, addr))
        return false;
    const uint64_t idx = chunk_of(addr).idx, bit = 1ull << (idx % 64u);
    return rec_now(idx) == 0u &&
           (__atomic_load_n(&g_laps.skip[idx / 64u], __ATOMIC_RELAXED) & bit) == 0u;
}

/* The copy goes from the pick to the caller. */
static uint32_t take_copy(O2nZramPick *pick) {
    const uint32_t rec = pick->copy;
    pick->copy = 0u;
    return rec;
}

void o2n_zram_drop_copy(O2nZramPick *pick) {
    const uint32_t rec = take_copy(pick);
    if (rec != 0u)
        store_free(rec);
}

void o2n_zram_pack(O2nZramPick *pick) {
    const Chunk c = chunk_of(pick->addr);
    const void *data = (const void *)(uintptr_t)c.at;
    pick->copy = 0u;
    if (g_o2n_reclaim_ops.plain(c.at, c.size) &&
        o2n_safe_copy(g_work.copy, data, (size_t)c.size) == 0)
        pick->copy = pack(&c);
    else
        refused(c.idx, &g_n.unread);
}

bool o2n_zram_in_store(uint64_t addr, uint64_t size) {
    return g_store.at != 0u && addr < g_store.at + STORE_SIZE &&
           addr + size > g_store.at;
}

/* Packs a chunk and returns its memory in one go, for a thread that waits for
   memory: one the game has (fresh), or else one on probation. */
uint64_t o2n_zram_squeeze(uint64_t addr, bool fresh) {
    const Chunk c = chunk_of(addr);
    if (!o2n_commit_whole(&g_o2n_commit, c.at))
        return 0u;
    const bool had = fresh && claim_from_game(c.idx);
    if (!had && !claim_from_probation(c.idx))
        return 0u;
    const uint64_t hidden = had ? hide(&c) : o2n_heap_b(c.at);
    if (hidden == 0u) {
        rec_set(c.idx, 0u);
        return 0u;
    }

    memcpy(g_work.copy, (const void *)(uintptr_t)hidden, (size_t)c.size);
    const uint32_t pages = pack_copy(&c);
    const uint32_t p = pages != 0u ? trade(&c, hidden, pages) : NO_PAGE;
    if (p == NO_PAGE)
        return stays(&c);
    const uint64_t saved = left(&c, store_write(p, pages));
    o2n_commit_oom_freed();
    g_n.squeezed++;
    g_n.cold += !had;
    return saved;
}

/* Moves the records in the reserve out of it, as far as there is memory. */
void o2n_zram_reserve_tidy(void) {
    if (!g_on)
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
            memcpy(store_at(to + 1u), store_at(rec), (size_t)pages * O2N_COMMIT_PAGE);
            rec_set(idx, to + 1u);
            pages_mark(from, pages, false);
            g_n.tidied++;
        }
        g_res[slot] = 0u;
    }
}

static void probe(uint64_t addr) {
    const Chunk c = chunk_of(addr);
    if (g_probation.n >= PROBE_MAX || !o2n_commit_whole(&g_o2n_commit, c.at) ||
        !claim_from_game(c.idx))
        return;
    const bool hidden = hide(&c) != 0u;
    if (hidden) {
        const uint32_t end = (g_probation.head + g_probation.n++) % PROBE_MAX;
        g_probation.at[end].t = armGetSystemTick();
        g_probation.at[end].addr = c.at;
        __atomic_fetch_add(&g_probation.hidden, 1u, __ATOMIC_RELAXED);
        g_n.probed++;
    }
    rec_set(c.idx, hidden ? O2N_ZREC_PROBE : 0u);
}

void o2n_zram_probe(const O2nZramPick *picks, uint32_t n) {
    for (const O2nZramPick *end = picks + n; picks < end; picks++)
        probe(picks->addr);
}

/* The oldest first; one that came back since is dropped from the list here. */
uint32_t o2n_zram_cold(O2nZramPick *picks, uint32_t room, uint64_t min_age_ns) {
    const u64 t = armGetSystemTick();
    uint32_t found = 0u;
    for (; found < room && g_probation.n != 0u; g_probation.n--) {
        const uint64_t at = g_probation.at[g_probation.head].addr;
        if (armTicksToNs(t - g_probation.at[g_probation.head].t) < min_age_ns)
            break;
        g_probation.head = (g_probation.head + 1u) % PROBE_MAX;
        if (rec_now(chunk_of(at).idx) == O2N_ZREC_PROBE)
            picks[found++] = (O2nZramPick){.addr = at};
    }
    return found;
}

bool o2n_zram_read_cold(const O2nZramPick *pick) {
    const Chunk c = chunk_of(pick->addr);
    if (rec_swap(c.idx, O2N_ZREC_PROBE, O2N_ZREC_BUSY) != O2N_ZREC_PROBE)
        return false;
    memcpy(g_work.copy, (const void *)(uintptr_t)o2n_heap_b(c.at), (size_t)c.size);
    rec_set(c.idx, O2N_ZREC_PROBE); /* still on it, as nobody saw the copying */
    return true;
}

void o2n_zram_pack_read(O2nZramPick *pick) {
    const Chunk c = chunk_of(pick->addr);
    pick->copy = pack(&c);
}

/* The copy holds what read_cold saw: nobody could write since, as a write would
   have ended the probation. */
uint64_t o2n_zram_evict(O2nZramPick *pick) {
    const Chunk c = chunk_of(pick->addr);
    const bool mine = claim_from_probation(c.idx);
    if (mine && pick->copy != 0u) {
        if (o2n_commit_svc_unmap(o2n_heap_b(c.at), c.size) == 0u) {
            g_n.cold++;
            return left(&c, take_copy(pick));
        }
        g_n.failed++;
    }
    o2n_zram_drop_copy(pick);
    return mine ? stays(&c) : 0u;
}

uint32_t o2n_zram_probing(void) {
    return __atomic_load_n(&g_probation.hidden, __ATOMIC_RELAXED);
}

/* Whether a chunk that nobody can write is what its copy says, and its memory went. */
static bool gave_up(const Chunk *c, uint32_t rec) {
    if (!same_data(c, rec, c->at)) {
        g_n.changed++;
        skip_set(c->idx);
        return false;
    }
    rec_set(c->idx, O2N_ZREC_BUSY); /* no thread of the game runs */
    if (g_o2n_reclaim_ops.unmap(c->at, c->size) == 0u)
        return true;
    rec_set(c->idx, 0u);
    g_n.failed++;
    return false;
}

/* With the game paused: write protected, compared, unmapped. */
uint64_t o2n_zram_give(O2nZramPick *pick) {
    const Chunk c = chunk_of(pick->addr);
    const O2nReclaimOps *ops = &g_o2n_reclaim_ops;
    if (pick->copy != 0u && rec_now(c.idx) == 0u && o2n_commit_whole(&g_o2n_commit, c.at) &&
        ops->plain(c.at, c.size) && ops->protect(c.at, c.size, false) == 0u) {
        if (gave_up(&c, pick->copy))
            return left(&c, take_copy(pick));
        (void)ops->protect(c.at, c.size, true);
    }
    o2n_zram_drop_copy(pick);
    return 0u;
}

void o2n_zram_log_recent(uint64_t now) {
    if (g_on)
        touched_check(); /* the fault that crashed may be one */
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
    if (!waits(until, now) || left > wait_laps(WAIT_LEVELS))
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
        if (out_no_more(__atomic_load_n(&g_laps.until[idx], __ATOMIC_RELAXED), now, waiting))
            over |= bits & -bits;
    }
    return over;
}

/* A new lap: what was skipped may be tried again, but for the hot ones. Those
   are let go when their own wait is over, without the backoff all together. */
static void new_lap(bool waiting) {
    const uint64_t words = (chunk_count() + 63u) / 64u;
    const uint64_t lap = __atomic_add_fetch(&g_laps.n, 1u, __ATOMIC_RELAXED);
    if (!g_laps.backoff && lap % ZRAM_HOT_LAPS == 0u) {
        for (uint64_t k = 0; k < words; k++)
            __atomic_store_n(&g_laps.hot[k], 0u, __ATOMIC_RELEASE);
    }
    for (uint64_t k = 0; k < words; k++) {
        uint64_t *hot = &g_laps.hot[k];
        if (g_laps.backoff) {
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
        __atomic_store_n(&g_laps.skip[k], __atomic_load_n(hot, __ATOMIC_ACQUIRE), __ATOMIC_RELAXED);
    }
}

/* The seconds a lap lasts at least: hardly anything left to pick makes it shorter. */
void o2n_zram_searched(O2nZramNeed need, bool few) {
    static const uint8_t k_lap[][2] = {
        [O2N_ZRAM_CALM] = {60, 30},
        [O2N_ZRAM_SHORT] = {10, 5},
        [O2N_ZRAM_WAITED_FOR] = {1, 0},
    };
    const u64 now = armGetSystemTick();
    if (g_laps.began == 0u) {
        g_laps.began = now;
    } else if (armTicksToNs(now - g_laps.began) >= k_lap[need][few] * 1000000000ull) {
        g_laps.began = now;
        new_lap(need == O2N_ZRAM_WAITED_FOR);
    }
}

/* Whether the store fits below the side range, above the heap's second view. */
static bool store_fits(uint64_t base) {
    return base > g_o2n_gate.lazy_alias && o2n_mem_look(base, base + STORE_SIZE).free;
}

/* n zeroed items, or NULL; the bytes are added to *sum. */
static void *zeroed(size_t n, size_t each, size_t *sum) {
    *sum += n * each;
    return calloc(n, each);
}

static void *room(size_t bytes, size_t *sum) {
    *sum += bytes;
    return malloc(bytes);
}

/* The tables of the backoff; without memory for them it stays off. */
static void backoff_make(size_t chunks, size_t *sum) {
    size_t bytes = 0u;
    uint8_t *level = zeroed(chunks, sizeof(*level), &bytes);
    uint16_t *until = zeroed(chunks, sizeof(*until), &bytes);
    g_laps.backoff = level != NULL && until != NULL;
    if (g_laps.backoff) {
        g_laps.level = level;
        g_laps.until = until;
        *sum += bytes;
        return;
    }
    free(until);
    free(level);
    O2N_ERR("RAM compression: chunks that keep coming back are not left out for longer (no memory: %lu KiB)",
            LU(bytes >> 10));
}

/* The marks of the chunks and the store's page map. */
static void maps_make(size_t chunks, bool backoff, size_t *sum) {
    const size_t words = (chunks + 63u) / 64u;
    g_laps.skip = zeroed(words, sizeof(uint64_t), sum);
    g_laps.was = zeroed(words, sizeof(uint64_t), sum);
    g_laps.hot = zeroed(words, sizeof(uint64_t), sum);
    if (backoff)
        backoff_make(chunks, sum);
    g_store.taken = zeroed(STORE_PAGES / 64u, sizeof(uint64_t), sum);
}

/* The room to work on a chunk in. */
static void work_make(size_t chunk, size_t *sum) {
    g_work.copy = room(chunk, sum);
    g_work.unpacked = o2n_heap_alias_on() ? NULL : room(chunk, sum);
    g_work.packed = room(chunk + 16u, sum);
    g_work.places = room(sizeof(*g_work.places) << O2N_LZ4_HASH_LOG, sum);
}

/* Whether there was memory for all that the two made, but for the backoff. */
static bool all_made(void) {
    const bool maps = g_laps.skip != NULL && g_laps.was != NULL && g_laps.hot != NULL &&
                      g_store.taken != NULL;
    return maps && g_work.copy != NULL && (o2n_heap_alias_on() || g_work.unpacked != NULL) &&
           g_work.packed != NULL && g_work.places != NULL;
}

/* From here on commit.c and the exception entry come here: with the records, so
   those go last. */
static void hook_in(O2nCommit *heap, uint32_t *records, uint8_t *stack) {
    g_o2n_zstack_top = (uint64_t)(uintptr_t)(stack + O2N_ENTRY_STACK);
    heap->zin = zin;
    heap->zdrop = zdrop;
    __atomic_store_n(&heap->zrec, records, __ATOMIC_RELEASE);
    g_on = true;
}

O2nZramMode o2n_zram_start(bool backoff) {
    O2nCommit *const heap = &g_o2n_commit;
    const uint64_t side = g_o2n_gate.lazy_side;
    if (!heap->enabled || !side || heap->shift > 16u || !o2n_commit_safe_reads()) {
        O2N_ERR("RAM compression: off (needs lazy memory with its side range, chunks of at most 64 KiB and the safe copy)");
        return O2N_ZRAM_OFF;
    }
    const uint64_t base = side - STORE_SIZE;
    if (!store_fits(base)) {
        O2N_ERR("RAM compression: off (the addresses below the side range, where its store goes, are taken)");
        return O2N_ZRAM_OFF;
    }

    const size_t chunks = (size_t)chunk_count();
    size_t bytes = O2N_ENTRY_STACK;
    uint32_t *records = zeroed(chunks, sizeof(*records), &bytes);
    maps_make(chunks, backoff, &bytes);
    work_make((size_t)1 << heap->shift, &bytes);
    uint8_t *stack = memalign(16, O2N_ENTRY_STACK); /* the exception entry calls C on it */
    const bool ours = o2n_mem_reserve(base, STORE_SIZE) != NULL;
    if (records == NULL || !all_made() || stack == NULL || !ours) {
        O2N_ERR("RAM compression: off (no memory for its bookkeeping, or the store's range could not be reserved)");
        return O2N_ZRAM_OFF;
    }

    g_store.at = base;
    const uint32_t rc = store_map(reserve_first(), ZRAM_RESERVE_PAGES);
    if (rc != 0u) {
        O2N_ERR("RAM compression: off (no memory for the part of its store that is always mapped: 0x%x)", rc);
        return O2N_ZRAM_OFF;
    }
    hook_in(heap, records, stack);
    O2N_INFO("RAM compression: on; store 0x%lx+0x%lx, %lu KiB of bookkeeping", LU(base),
             LU(STORE_SIZE), LU(bytes >> 10));
    return o2n_zram_mode();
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
    O2nZramPick pick = {.addr = addr};
    o2n_zram_pack(&pick);
    return o2n_zram_give(&pick);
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

    O2nZramPick stale = {.addr = addr};
    o2n_zram_pack(&stale);
    w[7] = 1u; /* lands after the copy was made, so the copy is stale */
    t->dirty = o2n_zram_give(&stale);
    w[8] = 2u; /* the refused chunk has to stay mapped and writable */
    t->settled = squeeze_once(addr);
}

/* The first chunk is all the heap has during the test, and it has none after. */
static bool trial_on_first_chunk(O2nCommit *heap, ZramTrial *t) {
    const uint64_t size = 1ull << heap->shift;
    __atomic_store_n(&heap->limit, size, __ATOMIC_RELEASE);
    const bool backed = o2n_commit_range(heap, heap->base, size) == 0u;
    if (backed)
        zram_trial(heap->base, size, t);
    __atomic_store_n(&heap->limit, 0u, __ATOMIC_RELEASE);
    (void)o2n_commit_release(heap);
    return backed;
}

/* The game's own numbers start from zero, and nothing is marked. */
static void forget_trial(const O2nCommit *heap) {
    g_n.made = g_n.back = g_n.changed = g_n.saved = 0u;
    g_n.back_ns_max = g_n.back_ns_total = 0u;
    g_n.again = g_n.touched = 0u;
    g_store.cursor = 0u;
    new_lap(false); /* what the trial left to be skipped */
    g_laps.n = 0u;
    g_returns.n = 0u;
    g_returns.far = __atomic_load_n(&heap->repeat_far, __ATOMIC_RELAXED);
    memset(g_laps.was, 0, o2n_commit_bitmap_words(heap->cap, heap->shift) * sizeof(*g_laps.was));
}

void o2n_zram_self_test(void) {
    O2nCommit *const heap = &g_o2n_commit;
    if (!g_on || heap->limit != 0u) {
        O2N_INFO("RAM compression self-test: skipped (limit 0x%lx)", LU(heap->limit));
        return;
    }
    o2n_summary_write("Stopped in the RAM compression self-test at boot (a read of a compressed chunk did not resume). See last.log.");
    O2N_INFO("RAM compression self-test: on 0x%lx (if the log ends here, the exception entry does not bring a compressed chunk back)",
             LU(heap->base));
    o2n_logfile_pump();

    ZramTrial t = {0};
    const bool backed = trial_on_first_chunk(heap, &t);
    /* The fault path must have run exactly once, and the stale copy must have
       been refused because of the write, not for another reason. */
    g_on = backed && t.given != 0u && t.state == MemType_Unmapped && t.wrong == 0u &&
           g_n.back == 1u && t.dirty == 0u && g_n.changed == 1u && t.settled != 0u &&
           g_n.now == 0u && g_n.store_pages == 0u;
    O2N_INFO("RAM compression self-test: given back %lu of %lu bytes (then state 0x%x), "
             "read back with %lu words wrong in %lu us; a write after the copy %s; "
             "released with %lu chunks and %lu store pages left -> %s",
             LU(t.given), LU(1ull << heap->shift), t.state, LU(t.wrong),
             LU(g_n.back_ns_max / 1000ull), t.dirty ? "MISSED" : "caught", LU(g_n.now),
             LU(g_n.store_pages), g_on ? "ok" : "FAILED");
    forget_trial(heap);
}

/* ---- the status lines ---- */

static uint64_t us(uint64_t ns) {
    return ns / 1000u;
}

static void log_totals(bool final) {
    const uint64_t each_ns = g_n.back != 0u ? g_n.back_ns_total / g_n.back : 0u;
    O2N_INFO_LONG("RAM compression: %lu chunks compressed now in %lu KiB of store; "
                  "%lu made in all (%lu MiB saved at the time), %lu brought back "
                  "(%lu of them not for the first time; longest %lu us, %lu us on average; about %lu touched by another thread meanwhile); "
                  "%lu laps; left: %lu that do not compress, %lu not plain memory, %lu written meanwhile, %lu store full, %lu failed; "
                  "%lu copies bad; %lu named by SVCs, %lu held; %lu taken in NVN pools outside GPU blocks; "
                  "probation: %lu put on it, %lu came back warm, %lu given back cold, %u on it now; "
                  "restores at most %u a second, %u holds; squeezed for a thread waiting for memory %lu (%lu of them in the reserve, %lu moved out of it since)%s",
                  LU(g_n.now), LU(g_n.store_pages * O2N_COMMIT_PAGE >> 10), LU(g_n.made), LU(g_n.saved >> 20),
                  LU(g_n.back), LU(g_n.again), LU(us(g_n.back_ns_max)), LU(us(each_ns)),
                  LU(g_n.touched), LU(g_laps.n), LU(g_n.small), LU(g_n.unread), LU(g_n.changed),
                  LU(g_n.full), LU(g_n.failed), LU(g_n.bad), LU(g_n.named),
                  LU(g_n.held), LU(g_n.pool_ok), LU(g_n.probed), LU(g_n.warm), LU(g_n.cold),
                  o2n_zram_probing(), g_rate.most, g_rate.holds, LU(g_n.squeezed),
                  LU(g_n.reserved), LU(g_n.tidied), final ? "; final" : "");
}

/* The hot chunks whose wait is not over, by their level. */
static void log_backoff(void) {
    const uint16_t now = lap_now();
    uint32_t by[WAIT_LEVELS + 1u] = {0};
    for (uint64_t first = 0; first < chunk_count(); first += 64u) {
        uint64_t hot = __atomic_load_n(&g_laps.hot[first / 64u], __ATOMIC_ACQUIRE);
        for (; hot != 0u; hot &= hot - 1u) {
            const uint64_t idx = first + (uint64_t)__builtin_ctzll(hot);
            if (!waits(__atomic_load_n(&g_laps.until[idx], __ATOMIC_RELAXED), now))
                continue;
            const uint8_t level = __atomic_load_n(&g_laps.level[idx], __ATOMIC_RELAXED);
            by[level < WAIT_LEVELS ? level : WAIT_LEVELS]++;
        }
    }
    O2N_INFO("RAM compression: chunks out now by backoff level (0: never back again): 0 %u, 1 %u, 2 %u, 3 %u, 4 %u, 5 %u",
             by[0], by[1], by[2], by[3], by[4], by[5]);
}

/* What O2nGateNamer.kind stands for. */
static const char *named_as(uint32_t kind) {
    switch (kind) {
    case O2N_GATE_NAMED_HOLD:
        return "a range held for ldr:ro";
    case O2N_GATE_NAMED_MSG:
        return "the IPC message";
    case O2N_GATE_NAMED_BUF:
        return "an IPC buffer";
    case O2N_GATE_NAMED_PTR:
        return "the 256 KiB after a heap address in its message";
    default:
        return "an argument";
    }
}

/* Chunks that SVCs in flight kept here since the last such line. */
static void log_named(void) {
    const Named *w = &g_calls.widest;
    uint32_t taken = 0u, without = 0u;
    o2n_gate_inflight_slots(&taken, &without);
    O2N_INFO_LONG("RAM compression: since the last line %lu chunks were not taken because an SVC in flight names them "
                  "(the widest: svc 0x%x of the thread with TLS 0x%lx, %s, [0x%lx, +0x%lx)) and %lu because the SVCs in flight could not be listed "
                  "(why 0x%x); in-flight slots taken %u of %u, %u threads without one",
                  LU(g_calls.named), w->who.svc, LU(w->who.owner), named_as(w->who.kind), LU(w->at),
                  LU(w->size), LU(g_calls.unlisted), g_calls.why, taken, O2N_GATE_MAX_THREADS,
                  without);
    g_calls.named = g_calls.unlisted = 0u;
    g_calls.why = 0u;
    g_calls.widest.size = g_calls.widest.at = 0u; /* the next one is the widest again */
}

void o2n_zram_log_status(bool final) {
    const bool news = g_n.made != 0u || g_n.unread != 0u;
    if (!g_on || !(news || final))
        return;
    log_totals(final);
    if (g_laps.backoff)
        log_backoff();
    if (g_calls.named + g_calls.unlisted != 0u)
        log_named();
}
