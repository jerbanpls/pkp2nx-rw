/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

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
