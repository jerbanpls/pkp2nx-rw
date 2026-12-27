/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- pool memory and RAM compression (supervisor thread) --------------------
   The GPU reads a pool only through deko3d memory blocks: one over the whole
   pool (h->mb) or one for each window (h->win). RAM compression keeps its
   hands off all pool memory, or, with zram_pools, off the parts the GPU may
   read (gpu_part). The service thread makes the blocks: gpu_commit maps
   the memory, then the block is made, then it is put into its pool. */

static uint64_t pool_addr(const NvnPoolHost *h)
{
    return (uint64_t)(uintptr_t)h->cpu;
}

void o2n_nvn_pool_spans(O2nSpanFn *fn, void *ctx)
{
    uint32_t s = 0;
    for (const NvnPoolHost *h; (h = next_pool(&s)) != NULL;) {
        if (h->cpu && h->size) {
            fn(ctx, pool_addr(h), h->size);
        }
    }
}

/* The memory of the block being made, which no pool shows yet. It stays until
   the next block, and by then this one is in its pool. The service thread
   writes it and the supervisor reads it; the turn is odd during a write, so
   that half of one is never taken. */
static struct {
    uint32_t turn;
    MemSpan span;
} g_gpu_pend;

/* Service thread, before gpu_commit looks at the chunks. The full fence keeps
   its reads of their states behind this: else both sides could miss what the
   other does. */
static void gpu_pend_set(MemSpan s)
{
    const uint32_t writing = g_gpu_pend.turn | 1u;
    __atomic_store_n(&g_gpu_pend.turn, writing, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE); /* the odd turn is seen before the span */
    __atomic_store_n(&g_gpu_pend.span.lo, s.lo, __ATOMIC_RELAXED);
    __atomic_store_n(&g_gpu_pend.span.hi, s.hi, __ATOMIC_RELAXED);
    __atomic_store_n(&g_gpu_pend.turn, writing + 1u, __ATOMIC_SEQ_CST);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
}

/* Supervisor. Empty (lo is not below hi) when there was none. */
static MemSpan gpu_pend_get(void)
{
    for (;;) {
        const uint32_t turn = __atomic_load_n(&g_gpu_pend.turn, __ATOMIC_SEQ_CST);
        const MemSpan s = {.lo = __atomic_load_n(&g_gpu_pend.span.lo, __ATOMIC_RELAXED),
                           .hi = __atomic_load_n(&g_gpu_pend.span.hi, __ATOMIC_RELAXED)};
        __atomic_thread_fence(__ATOMIC_ACQUIRE); /* the turn is read again after the span */
        const bool same = __atomic_load_n(&g_gpu_pend.turn, __ATOMIC_RELAXED) == turn;
        if (same && !(turn & 1u)) {
            return s;
        }
    }
}

static bool span_meets(MemSpan a, MemSpan b)
{
    return a.lo < b.hi && b.lo < a.hi;
}

/* What the GPU may read of a pool, as far as a span asked about reaches. */
typedef struct {
    MemSpan pool;
    bool all;         /* the whole pool, not only the windows with a block */
    NvnRange **win;   /* one for each piece of it (NVN_RANGE_SHIFT); */
    uint64_t at, end; /* those not looked at yet */
} GpuPart;

/* The list of windows is loaded before anything else of the pool. For a block
   over all of it the service thread shows the block and then takes the windows
   away: seen the other way round, the pool could look free in between. */
static GpuPart gpu_part(const NvnPoolHost *h, MemSpan want)
{
    const uint64_t base = pool_addr(h);
    GpuPart p = {.pool = {base, base + h->size}, .all = !g_gpu_pools_on};
    const uint64_t lo = want.lo > base ? want.lo : base;
    const uint64_t hi = want.hi < p.pool.hi ? want.hi : p.pool.hi;
    if (p.all || lo >= hi) {
        return p;
    }
    p.win = __atomic_load_n(&h->part.win, __ATOMIC_ACQUIRE);
    /* A block over all of it; or the runtime itself reads it (command memory);
       or the GPU reaches it by another pool or another way than its windows. */
    const uint32_t other_way = NVN_POOL_PHYSICAL | NVN_POOL_VIRTUAL | NVN_POOL_SHADER_CODE;
    p.all = __atomic_load_n(&h->mb, __ATOMIC_ACQUIRE) || h->virt.alias ||
            __atomic_load_n(&h->cmdmem, __ATOMIC_RELAXED) || (h->flags & other_way) ||
            (base | h->size) % 0x1000u;
    if (p.win && !p.all) {
        const uint64_t have = __atomic_load_n(&h->part.nwin, __ATOMIC_RELAXED);
        const uint64_t last = (hi - 1 - base) >> NVN_RANGE_SHIFT;
        p.at = (lo - base) >> NVN_RANGE_SHIFT;
        p.end = last < have ? last + 1 : have;
    }
    return p;
}

/* The next window with a block: false after the last. */
static bool gpu_part_next(GpuPart *p, MemSpan *window)
{
    while (p->at < p->end) {
        const uint64_t w = p->at++;
        if (__atomic_load_n(&p->win[w], __ATOMIC_ACQUIRE)) {
            const uint64_t lo = p->pool.lo + (w << NVN_RANGE_SHIFT);
            const uint64_t hi = lo + (1ull << NVN_RANGE_SHIFT);
            *window = (MemSpan){lo, hi < p->pool.hi ? hi : p->pool.hi};
            return true;
        }
    }
    return false;
}

/* The memory RAM compression must not touch. */
void o2n_nvn_gpu_spans(O2nSpanFn *fn, void *ctx)
{
    /* Without the parts all pool memory is held, and this block is over some. */
    const MemSpan pend = g_gpu_pools_on ? gpu_pend_get() : (MemSpan){0};
    if (pend.lo < pend.hi) {
        fn(ctx, pend.lo, pend.hi - pend.lo);
    }
    uint32_t s = 0;
    for (const NvnPoolHost *h; (h = next_pool(&s)) != NULL;) {
        if (!h->cpu || !h->size) {
            continue;
        }
        GpuPart p = gpu_part(h, (MemSpan){0, UINT64_MAX});
        if (p.all) {
            fn(ctx, p.pool.lo, h->size);
        }
        for (MemSpan window; gpu_part_next(&p, &window);) {
            fn(ctx, window.lo, window.hi - window.lo);
        }
    }
}

/* The same question for one range. */
O2nGpuHold o2n_nvn_gpu_hold(uint64_t addr, uint64_t size)
{
    const MemSpan want = {addr, addr + size};
    /* The block being made before the pools: it may get into its pool in
       between, never out of both. */
    if (g_gpu_pools_on) {
        const MemSpan pend = gpu_pend_get();
        if (pend.lo < pend.hi && span_meets(want, pend)) {
            return O2N_GPU_HOLDS;
        }
    }
    O2nGpuHold hold = O2N_GPU_NO_POOL;
    uint32_t s = 0;
    for (const NvnPoolHost *h; (h = next_pool(&s)) != NULL;) {
        const uint64_t base = pool_addr(h);
        if (!base || !h->size || !span_meets(want, (MemSpan){base, base + h->size})) {
            continue;
        }
        GpuPart p = gpu_part(h, want);
        MemSpan window;
        if (p.all || gpu_part_next(&p, &window)) {
            return O2N_GPU_HOLDS;
        }
        hold = O2N_GPU_POOL_FREE;
    }
    return hold;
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

/* What a census (NvnCensus) counted, a line for textures and one for buffers.
   "ends at" is an offset within one pool: the highest one where pools share
   the census. */
static void census_textures_log(const char *whose, const NvnCensus *k)
{
    static const char *const k_side[] = {"up to 256", ", 512", ", 1K", ", 2K", ", 4K", ", more"};
    enum { SIDES = sizeof(k_side) / sizeof(k_side[0]) };
    _Static_assert(SIDES == sizeof(k->side_bytes) / sizeof(k->side_bytes[0]),
                   "a name for each size");
    char sides[192];
    Text t = text_in(sides, sizeof(sides));
    for (uint32_t i = 0; i < SIDES; i++) {
        text_add(&t, "%s %lu", k_side[i], IN_MIB(k->side_bytes[i]));
    }
    O2N_INFO("memory: %s textures: %lu made (%lu MiB) and %lu MiB of them freed, so %lu live; "
             "the highest ends at %lu MiB. In MiB: with mip levels %lu, compressible %lu; by "
             "the largest side %s",
             whose, UL(k->tex), IN_MIB(k->tex_bytes), IN_MIB(k->tex_freed_bytes),
             UL(k->tex - k->tex_freed), IN_MIB(k->tex_high), IN_MIB(k->tex_mipped_bytes),
             IN_MIB(k->tex_compressible_bytes), sides);
}

static void census_buffers_log(const char *whose, const NvnCensus *k)
{
    O2N_INFO("memory: %s buffers: %lu alive of %lu; of %lu MiB in all %lu MiB were freed, and "
             "the highest ends at %lu MiB",
             whose, UL(k->buf - k->buf_freed), UL(k->buf), IN_MIB(k->buf_bytes),
             IN_MIB(k->buf_freed_bytes), IN_MIB(k->buf_high));
}

/* Entry 0 is for all pools from NVN_CENSUS_POOLS on. */
static void census_log(uint32_t entry)
{
    const NvnCensus *const k = &g_nvn_census[entry];
    char whose[40];
    if (entry) {
        snprintf(whose, sizeof(whose), "pool %u", entry);
    } else {
        snprintf(whose, sizeof(whose), "pools %u and higher", NVN_CENSUS_POOLS);
    }
    if (k->tex) {
        census_textures_log(whose, k);
    }
    if (k->buf) {
        census_buffers_log(whose, k);
    }
}

/* The copy of a sampled chunk, made with the safe read. The census of lazy
   memory and the one of a game's own never run at once. */
static struct {
    _Alignas(16) uint8_t copy[O2N_LZ4_MAX_IN];
} g_chunk;

/* A trial of what RAM compression would gain outside the pools: the sampled
   chunks there are packed with LZ4 as it would store them (64 KiB blocks in
   whole 4 KiB pages). A hash of each tells how many are still the same at the
   next status line, as only those are worth it. */
typedef struct {
    uint64_t chunks, raw, stored, small; /* small: they shrank below 3/4 */
    uint64_t seen, same;                 /* since the last status line */
} LzTrial;

/* The chunks of the last status line. A chunk's place is its number among the
   sampled ones: 4096 of them reach over 15 GiB, so none takes another's. */
enum { TRIAL_PLACES = 4096 };
static struct TrialSeen {
    uint32_t id; /* the chunk's index + 1; 0: none */
    uint32_t hash;
} g_trial_seen[TRIAL_PLACES];

/* The compressor's room, too much for the stack. */
static struct {
    uint8_t out[O2N_LZ4_MAX_IN * 3 / 4];
    uint16_t table[1u << O2N_LZ4_HASH_LOG];
} g_trial_lz4;

/* Only ever compared with that of the same chunk a status line earlier: FNV-1a
   with words in place of bytes. */
static uint32_t chunk_hash(const uint8_t *p, size_t n)
{
    const uint64_t prime = 0x100000001b3ull;
    uint64_t h = 0xcbf29ce484222325ull, word;
    for (const uint8_t *const end = p + n; p < end; p += sizeof(word)) {
        memcpy(&word, p, sizeof(word));
        h ^= word;
        h *= prime;
    }
    return (uint32_t)(h ^ h >> 32);
}

/* Tries the chunk in g_chunk, number idx of the game's memory. */
static void trial_chunk(LzTrial *t, uint64_t idx, size_t n)
{
    const size_t packed =
        o2n_lz4_compress(g_chunk.copy, n, g_trial_lz4.out, n * 3 / 4, g_trial_lz4.table);
    t->chunks++;
    t->raw += n;
    if (packed) {
        t->small++;
        /* Two bytes in front of the data hold its length. */
        t->stored += O2N_ALIGN_UP((uint64_t)packed + 2, 0x1000ull);
    } else {
        t->stored += n;
    }
    const struct TrialSeen now = {(uint32_t)idx + 1, chunk_hash(g_chunk.copy, n)};
    struct TrialSeen *const place = &g_trial_seen[idx / ZERO_SAMPLE_STRIDE % TRIAL_PLACES];
    if (place->id == now.id) {
        t->seen++;
        t->same += place->hash == now.hash;
    }
    *place = now;
}

static void trial_log(const LzTrial *t)
{
    if (t->chunks) {
        O2N_INFO_LONG("memory: compression trial outside the pools, with LZ4 in blocks of 64 KiB "
                      "kept in pages of 4 KiB: %lu chunks not all zero (%lu MiB) come to %lu%% of "
                      "their size; %lu%% of them get below 3/4. Of %lu there at the status line "
                      "before, %lu%% are unchanged",
                      UL(t->chunks), IN_MIB(t->raw), percent(t->stored, t->raw),
                      percent(t->small, t->chunks), UL(t->seen), percent(t->same, t->seen));
    }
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
    uint64_t total, used;
    (void)process_ask(InfoType_TotalMemorySize, &total);
    (void)process_ask(InfoType_UsedMemorySize, &used);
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

/* Copies chunk a to g_chunk. False: it is gone by now, or too large. */
static bool chunk_copy(uint64_t a, uint64_t n)
{
    return n <= sizeof(g_chunk.copy) &&
           !o2n_safe_copy(g_chunk.copy, (const void *)(uintptr_t)a, n);
}

/* What the kernel has at an address: false if it does not say. */
static bool kernel_block(uint64_t at, MemoryInfo *m)
{
    u32 page_info;
    return R_SUCCEEDED(svcQueryMemory(m, &page_info, at));
}

static uint32_t chunk_zero_pages(void)
{
    uint32_t zero = 0;
    for (size_t page = 0; page < sizeof(g_chunk.copy); page += ZERO_SAMPLE_PAGE) {
        const uint64_t *w = (const uint64_t *)(g_chunk.copy + page);
        const uint64_t *const end = w + ZERO_SAMPLE_PAGE / sizeof(*w);
        while (w < end && !*w) {
            w++;
        }
        zero += w == end;
    }
    return zero;
}

/* A look at the memory of a game without lazy memory, which maps its memory
   itself: one 64 KiB chunk in ZERO_SAMPLE_STRIDE of its plain memory. */
typedef struct {
    uint64_t base;
    SampleGate gate;
    uint64_t mapped;       /* bytes */
    uint64_t seen, pooled; /* chunks looked at, and those of them in pools */
    uint64_t pages, zero;  /* outside the pools */
    bool stopped;          /* a thread began to wait for memory */
    LzTrial trial;
} OwnLook;

/* The sampled chunks that lie in [at, end), plain memory. */
static void own_look_block(OwnLook *k, uint64_t at, uint64_t end)
{
    const uint64_t chunk = sizeof(g_chunk.copy), step = ZERO_SAMPLE_STRIDE * chunk;
    k->mapped += end - at;
    for (uint64_t a = k->base + (at - k->base + step - 1) / step * step; a + chunk <= end;
         a += step) {
        const bool in_pool = ms_in_pool(a);
        if (sample_must_stop(&k->gate)) {
            k->stopped = true;
            return;
        }
        if (!in_pool && !chunk_copy(a, chunk)) {
            continue; /* unmapped since the query */
        }
        k->seen++;
        if (in_pool) {
            k->pooled++;
            continue;
        }
        const uint32_t pages = chunk / ZERO_SAMPLE_PAGE, zero = chunk_zero_pages();
        k->pages += pages;
        k->zero += zero;
        if (zero < pages) {
            trial_chunk(&k->trial, (a - k->base) / chunk, chunk);
        }
    }
}

static void own_look_log(const OwnLook *k, bool final)
{
    const uint64_t outside = k->seen ? k->mapped / k->seen * (k->seen - k->pooled) : 0;
    O2N_INFO("memory: the game has %lu MiB mapped of its own; %lu of the %lu chunks looked at (1 "
             "in %u) are in NVN pools, which leaves about %lu MiB for other things, %lu%% of it "
             "zero pages%s%s",
             IN_MIB(k->mapped), UL(k->pooled), UL(k->seen), ZERO_SAMPLE_STRIDE, IN_MIB(outside),
             percent(k->zero, k->pages), final ? "; final" : "",
             k->stopped ? "; the look ended early, since a thread of the game had to wait for "
                          "memory"
                        : "");
}

/* With Diagnostics: how much of such a game's own memory lies outside the NVN
   pools, and what compressing it could save. */
static void own_memory_log(bool final)
{
    if (!g_o2n_gfx.diagnostics || !o2n_commit_safe_reads() || !gb_up()) {
        return;
    }
    OwnLook k = {.base = g_o2n_gb.base, .gate = sample_gate()};
    if (sample_thread_waits() || (!final && (k.gate.waited || k.gate.low))) {
        O2N_INFO("memory: no look at the game's own memory this time: one of its threads waited "
                 "for memory, or less than 128 MiB were free");
        return;
    }
    const uint64_t top = k.base + g_o2n_gb.size;
    ms_pools_begin();
    uint32_t s = 0;
    for (const NvnPoolHost *h; (h = next_pool(&s)) != NULL;) {
        if (pool_addr(h) >= k.base && pool_addr(h) < top) {
            g_ms_pools.slot[g_ms_pools.n++] = s;
        }
    }
    ms_pools_sort();
    MemoryInfo m;
    for (uint64_t at = k.base; at < top && !k.stopped && kernel_block(at, &m);) {
        const uint64_t next = m.addr + m.size, end = next < top ? next : top;
        if (next <= at) {
            break;
        }
        if (m.type == 0x05 /* Normal */ && (m.perm & Perm_R) && !m.attr) {
            own_look_block(&k, at, end);
        }
        at = end;
    }
    own_look_log(&k, final);
    trial_log(&k.trial);
}

/* A chunk marked mapped can still not be readable, and the read would fault:
   only what QueryMemory shows as readable plain memory, as the reclaim's
   prescan does (reclaim.c scan_page). Mapped for the GPU (DeviceShared to
   the kernel) or uncached is still plain memory, IPC-locked or borrowed is
   not. A chunk over two of the kernel's blocks is passed over. */
static bool ms_readable(uint64_t a, uint64_t n)
{
    MemoryInfo m;
    if (!kernel_block(a, &m) || a + n > m.addr + m.size || !(m.perm & Perm_R) ||
        (m.attr & ~(MemAttr_IsDeviceMapped | MemAttr_IsUncached))) {
        return false;
    }
    return m.type == 0x05 /* Normal */ ||
           (m.type == MemType_ModuleCodeMutable && o2n_heap_inside(a, n));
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
    LzTrial trial;                /* of chunks there */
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
    m->trial = (LzTrial){0};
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
    const O2nCommit *const c = &g_o2n_commit;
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
            !o2n_commit_whole(c, a) || !o2n_commit_mapped(c, a)) {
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
        if (g_o2n_gfx.diagnostics && (uint64_t)zero < pages && chunk_copy(a, chunk)) {
            trial_chunk(&m->trial, idx, chunk);
        }
    }
    return true;
}

static void ms_listed_log(const MsSample *m, bool sampled)
{
    bool shared = false;
    for (uint32_t i = 0; i < m->n; i++) {
        const uint32_t slot = m->pool[i].slot;
        const NvnPoolHost *const h = &g_nvn.pools[slot - 1];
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
            census_log(slot);
        } else {
            shared = true;
        }
    }
    if (shared) {
        census_log(0); /* one census for all of these: once */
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
    uint64_t mapped = 0, code_size = 0, code_mapped = 0, code_dropped = 0, code_stale = 0;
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
            code_stale += h->seen.stale * O2N_CODE_UNIT;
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
             "in size, with %lu MiB mapped and %lu MiB given back (%lu KiB had other code by then "
             "and stayed)",
             pools, IN_MIB(mapped), code, IN_MIB(code_size), IN_MIB(code_mapped),
             IN_MIB(code_dropped), UL(code_stale >> 10));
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

/* All of it is for info lines. Without those in the log the walk over the pools
   would only hold up the thread that finds memory for the game. */
void o2n_nvn_mem_status(bool final)
{
    if (!log_keeps(O2N_LOG_INFO)) {
        return;
    }
    if (!__atomic_load_n(&g_o2n_commit.limit, __ATOMIC_ACQUIRE)) {
        /* No lazy memory: nothing to count pages in. */
        pools_status_log();
        own_memory_log(final);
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
        const char *const step = g_o2n_step; /* the watchdog tells it if this hangs */
        g_o2n_step = "status: a sample of the game's memory";
        if (!ms_sample(&m, &gate)) {
            why_not = "ended early: a thread of the game was held up for want of memory";
        }
        g_o2n_step = step;
    }
    ms_listed_log(&m, !why_not);
    if (g_discard_pool) {
        O2N_INFO("memory: nvn_discard_pool: of pool %u %lu textures (%lu MiB) are not drawn so far",
                 g_discard_pool, UL(g_discarded), IN_MIB(g_discarded_bytes));
    }
    pools_status_log();
    const uint64_t pooled = ms_all_pools_log(), all = o2n_commit_bytes(&g_o2n_commit);
    const uint64_t outside = all > pooled ? all - pooled : 0;
    if (why_not) {
        O2N_INFO("memory: %lu MiB are mapped outside the pools (no count of zero pages: %s)%s",
                 IN_MIB(outside), why_not, final ? "; final" : "");
    } else {
        O2N_INFO("memory: %lu MiB are mapped outside the pools, %lu%% of it zero pages, going by 1 "
                 "chunk in %u (%lu more could not be read)%s",
                 IN_MIB(outside), percent(m.zero, m.pages), ZERO_SAMPLE_STRIDE, UL(m.unread),
                 final ? "; final" : "");
        trial_log(&m.trial);
    }
}
