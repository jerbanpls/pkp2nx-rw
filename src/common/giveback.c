// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/giveback.h>

#define CHUNK O2N_GB_CHUNK

/* Half-open range of bitmap indices. Whole chunks for ownership changes,
 * all touched chunks for faults and observations. */
typedef struct { uint64_t first, end; } Range;

static Range intersect(const O2nGiveback *g, uint64_t a, uint64_t bytes, bool touch)
{
    Range empty = {0,0};
    if (!g->bits || !bytes) return empty;
    if (a < g->base) {
        uint64_t skip = g->base-a;
        if (bytes <= skip) return empty;
        bytes -= skip;
        a = g->base;
    }
    uint64_t start = a-g->base;
    if (start >= g->size) return empty;
    uint64_t end = bytes > g->size-start ? g->size : start+bytes;
    uint64_t lo = start/CHUNK + (!touch && start%CHUNK);
    uint64_t hi = end/CHUNK + (touch && end%CHUNK);
    return lo < hi ? (Range){lo,hi} : empty;
}

static bool test_bit(const uint64_t *map, uint64_t index)
{
    if (!map) return false;
    uint64_t word = __atomic_load_n(map+index/64, __ATOMIC_ACQUIRE);
    return (word >> (index%64)) & 1;
}

static bool mark(uint64_t *map, uint64_t i, bool set)
{
    if (!map) return false;
    uint64_t mask = UINT64_C(1) << (i%64);
    uint64_t *word = map+i/64;
    if (set) return !(__atomic_fetch_or(word,mask,__ATOMIC_ACQ_REL) & mask);
    return (__atomic_fetch_and(word,~mask,__ATOMIC_ACQ_REL) & mask) != 0;
}

static uint64_t count_bytes(Range r, const uint64_t *map, const uint64_t *filter)
{
    uint64_t bytes = 0;
    for (uint64_t i=r.first; i<r.end; ++i)
        if (test_bit(map,i) && (!filter || test_bit(filter,i))) bytes += CHUNK;
    return bytes;
}

size_t o2n_gb_words(uint64_t size)
{
    return (size/CHUNK + 63)/64;
}

bool o2n_gb_init(O2nGiveback *g, uint64_t base, uint64_t size, uint64_t *bits)
{
    if (!bits || !size || (base|size)%CHUNK || size > UINT64_MAX-base) return false;
    *g = (O2nGiveback){.base=base, .size=size, .bits=bits};
    return true;
}

bool o2n_gb_is_out(const O2nGiveback *g, uint64_t addr)
{
    uint64_t offset = addr-g->base;
    return offset < g->size && test_bit(g->bits,offset/CHUNK);
}

uint64_t o2n_gb_out(const O2nGiveback *g, uint64_t addr, uint64_t size)
{
    return count_bytes(intersect(g,addr,size,false),g->bits,NULL);
}

uint64_t o2n_gb_drop_check(const O2nGiveback *g, uint64_t addr, uint64_t size)
{
    return count_bytes(intersect(g,addr,size,true),g->dropped,g->bits);
}

static uint64_t clear_range(O2nGiveback *g, Range r, bool forget)
{
    uint64_t changed = 0;
    for (uint64_t i=r.first; i<r.end; ++i) {
        if (forget) mark(g->dropped,i,false);
        if (mark(g->bits,i,false)) changed += CHUNK;
    }
    __atomic_fetch_sub(&g->out,changed,__ATOMIC_RELAXED);
    return changed;
}

uint64_t o2n_gb_forget(O2nGiveback *g, uint64_t addr, uint64_t size)
{
    return clear_range(g,intersect(g,addr,size,false),true);
}

/* Charge the range before publishing its bits. The exception path can
 * consume a mark as soon as the kernel releases the mapping. */
static bool release_run(O2nGiveback *g, Range r, O2nCommitMapFn unmap, bool drop)
{
    uint64_t bytes = (r.end-r.first)*CHUNK;
    uint64_t pending = __atomic_add_fetch(&g->out,bytes,__ATOMIC_RELAXED);
    for (uint64_t i=r.first; i<r.end; ++i) mark(g->bits,i,true);
    if (unmap(g->base+r.first*CHUNK,bytes)) {
        clear_range(g,r,false);
        return false;
    }
    for (uint64_t i=r.first; i<r.end; ++i) mark(g->dropped,i,drop);
    uint64_t peak = __atomic_load_n(&g->peak, __ATOMIC_RELAXED);
    while (peak < pending && !__atomic_compare_exchange_n(&g->peak, &peak, pending, true,
                                                          __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
    __atomic_fetch_add(&g->given, bytes, __ATOMIC_RELAXED);
    if (drop) __atomic_fetch_add(&g->drop_bytes, bytes, __ATOMIC_RELAXED);
    return true;
}

static uint64_t give_runs(O2nGiveback *g, Range r, const O2nGbOps *ops, bool drop)
{
    uint64_t start = r.first, total = 0;
    for (uint64_t i=start; i<=r.end; ++i) {
        if (i<r.end && !test_bit(g->bits,i) &&
            (drop || ops->all_zero((const void *)(uintptr_t)(g->base+i*CHUNK),CHUNK)==1))
            continue;
        if (start<i && release_run(g,(Range){start,i},ops->unmap,drop))
            total += (i-start)*CHUNK;
        start = i+1;
    }
    return total;
}

uint64_t o2n_gb_give(O2nGiveback *g, uint64_t addr, uint64_t size, const O2nGbOps *ops)
{
    return give_runs(g,intersect(g,addr,size,false),ops,false);
}

uint64_t o2n_gb_drop(O2nGiveback *g, uint64_t addr, uint64_t size, const O2nGbOps *ops)
{
    return give_runs(g,intersect(g,addr,size,false),ops,true);
}

uint32_t o2n_gb_back(O2nGiveback *g, uint64_t addr, uint64_t size, const O2nGbOps *ops)
{
    Range r = intersect(g,addr,size,true);
    uint64_t i = r.first;
    while (i < r.end) {
        if (!test_bit(g->bits,i)) { ++i; continue; }
        uint64_t first = i;
        do ++i; while (i<r.end && test_bit(g->bits,i));
        uint32_t rc = ops->map(g->base+first*CHUNK,(i-first)*CHUNK);
        if (rc) return rc;
        uint64_t bytes = clear_range(g,(Range){first,i},false);
        __atomic_fetch_add(&g->taken,bytes,__ATOMIC_RELAXED);
    }
    return 0;
}

/* Every step can be undone for a given word, so changing one word always
 * changes the result. The shift carries high bits down: with a multiply alone,
 * two words that both flip their top bit (two floats changing sign) would
 * cancel out. Four lanes keep the CPU's multiplier busy on large runs. */
static inline uint64_t mix(uint64_t lane, uint64_t word)
{
    lane = (lane ^ word) * UINT64_C(0xd6e8feb86659fd93);
    return lane ^ (lane >> 32);
}

uint64_t o2n_gb_hash(const void *p, size_t n)
{
    const uint64_t *words = p;
    uint64_t a = 1, b = 2, c = 3, d = 4;
    size_t count = n/8, i = 0;
    for (; count-i >= 4; i += 4) {
        a = mix(a,words[i]);
        b = mix(b,words[i+1]);
        c = mix(c,words[i+2]);
        d = mix(d,words[i+3]);
    }
    for (; i<count; ++i) a = mix(a,words[i]);
    return mix(mix(mix(mix(n,a),b),c),d);
}

static O2nReclaimResult reclaim(O2nGiveback *g, const O2nGbKept *run,
                                const O2nReclaimOps *ops, O2nGbKeep *k, O2nGbHashFn hash)
{
    uint64_t addr = run->addr, size = run->size;
    Range r = intersect(g,addr,size,false);
    if (!size || (r.end-r.first)*CHUNK != size || count_bytes(r,g->bits,NULL) ||
        !ops->plain(addr,size) || ops->protect(addr,size,false)) return O2N_RECLAIM_BUSY;
    const void *data = (const void *)(uintptr_t)addr;
    bool safe = k ? hash(data,size)==run->hash : ops->all_zero(data,size)==1;
    if (safe && release_run(g,r,ops->unmap,false)) {
        if (k) {
            for (uint64_t i=r.first; i<r.end; ++i)
                mark(k->lost,i,true);
        } else __atomic_fetch_add(&g->reclaimed, size, __ATOMIC_RELAXED);
        return O2N_RECLAIM_DONE;
    }
    ops->protect(addr,size,true);
    return safe ? O2N_RECLAIM_FAILED : O2N_RECLAIM_NOT_ZERO;
}

O2nReclaimResult o2n_gb_reclaim(O2nGiveback *g, uint64_t addr, uint64_t size,
                                const O2nReclaimOps *ops)
{
    O2nGbKept run = {addr,size,0};
    return reclaim(g,&run,ops,NULL,NULL);
}

O2nReclaimResult o2n_gb_reclaim_kept(O2nGbKeep *k, O2nGiveback *g, const O2nGbKept *e,
                                     const O2nReclaimOps *ops, O2nGbHashFn hash)
{
    return reclaim(g,e,ops,k,hash);
}

uint64_t o2n_gb_kept_check(const O2nGbKeep *k, const O2nGiveback *g, uint64_t addr,
                           uint64_t size)
{
    return count_bytes(intersect(g,addr,size,true),k->bits,NULL);
}

bool o2n_gb_kept_reused(const O2nGbKeep *k, const O2nGiveback *g, uint64_t addr, uint64_t size)
{
    return count_bytes(intersect(g,addr,size,true),k->reused,NULL) != 0;
}

bool o2n_gb_is_lost(const O2nGbKeep *k, const O2nGiveback *g, uint64_t addr)
{
    uint64_t offset = addr-g->base;
    return offset < g->size && test_bit(k->lost,offset/CHUNK);
}

uint64_t o2n_gb_keep_made_over(O2nGbKeep *k, const O2nGiveback *g, uint64_t addr, uint64_t size,
                               uint64_t *lost)
{
    Range r = intersect(g,addr,size,true);
    uint64_t noted = 0, gone = 0;
    for (uint64_t i=r.first; i<r.end; ++i) {
        bool saved = test_bit(k->bits,i), missing = test_bit(k->lost,i);
        if (saved || missing) mark(k->reused,i,true);
        if (saved) noted += CHUNK;
        if (missing && test_bit(g->bits,i)) gone += CHUNK;
    }
    if (lost) *lost = gone;
    return noted;
}

void o2n_gb_keep_forget(O2nGbKeep *k, const O2nGiveback *g, uint64_t addr, uint64_t size)
{
    Range r = intersect(g,addr,size,false);
    for (uint64_t i=r.first; i<r.end; ++i) {
        mark(k->lost,i,false);
        mark(k->reused,i,false);
    }
}

void o2n_gb_keep_remove(O2nGbKeep *k, const O2nGiveback *g, uint32_t i)
{
    if (i >= k->n) return;
    O2nGbKept run = k->e[i];
    Range r = intersect(g,run.addr,run.size,false);
    for (uint64_t j=r.first; j<r.end; ++j) mark(k->bits,j,false);
    k->bytes -= run.size;
    --k->n;
    for (; i<k->n; ++i) k->e[i] = k->e[i+1];
}

/* Entries that share memory with [from, to) are about to be replaced. */
static void forget_overlapping(O2nGbKeep *k, const O2nGiveback *g, uint64_t from, uint64_t to)
{
    /* From the newest down, so that a removal moves only entries already looked at. */
    for (uint32_t n = k->n; n != 0; --n) {
        const O2nGbKept *old = &k->e[n - 1];
        if (old->addr < to && from < old->addr + old->size)
            o2n_gb_keep_remove(k, g, n - 1);
    }
}

/* One entry for `count` chunks from chunk `at`; a full list drops its oldest first. */
static uint64_t remember_run(O2nGbKeep *k, const O2nGiveback *g, uint64_t at, uint64_t count,
                             O2nGbHashFn hash)
{
    const uint64_t addr = g->base + at * CHUNK;
    const uint64_t size = count * CHUNK;
    if (k->n == O2N_GB_KEEP_MAX) {
        k->pushed += k->e[0].size;
        o2n_gb_keep_remove(k, g, 0);
    }
    O2nGbKept *fresh = &k->e[k->n];
    *fresh = (O2nGbKept){addr, size, hash((const void *)(uintptr_t)addr, size)};
    k->n++;
    k->bytes += size;
    for (uint64_t j = 0; j != count; ++j) mark(k->bits, at + j, true);
    return size;
}

uint64_t o2n_gb_keep(O2nGbKeep *k, const O2nGiveback *g, uint64_t addr, uint64_t size,
                     O2nGbHashFn hash)
{
    const Range r = intersect(g, addr, size, false);
    if (r.first == r.end) return 0;
    forget_overlapping(k, g, g->base + r.first * CHUNK, g->base + r.end * CHUNK);

    /* The chunks that are not given out, in runs no longer than one entry takes. */
    uint64_t kept = 0;
    for (uint64_t at = r.first, next; at < r.end; at = next) {
        next = at + 1;
        if (test_bit(g->bits, at)) continue;
        while (next < r.end && next - at < O2N_GB_KEEP_RUN / CHUNK && !test_bit(g->bits, next))
            ++next;
        kept += remember_run(k, g, at, next - at, hash);
    }
    return kept;
}
