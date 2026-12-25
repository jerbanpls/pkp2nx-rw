/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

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
